#include "Window.h"

#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <dcomp.h>
#include <shellapi.h>
#include <urlmon.h>
#include <windowsx.h>
#include <wrl.h>

#include <WebView2.h>

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

void RouletteLog(const char* format, ...); // RouletteBM.cpp: Requiem's log

namespace
{
    constexpr UINT WM_ROULETTE_PUSH = WM_APP + 1;
    constexpr UINT WM_ROULETTE_OPEN = WM_APP + 2;
    constexpr UINT_PTR TIMER = 1;

    std::wstring Wide(const std::string& utf8)
    {
        if (utf8.empty())
            return {};
        const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), nullptr, 0);
        std::wstring s(n, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), s.data(), n);
        return s;
    }

    std::string Narrow(const wchar_t* text)
    {
        if (!text || !*text)
            return {};
        const int n = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
        std::string s(n > 0 ? n - 1 : 0, '\0');
        WideCharToMultiByte(CP_UTF8, 0, text, -1, s.data(), n, nullptr, nullptr);
        return s;
    }

    // The window's state, owned by its thread.
    struct State
    {
        Window::Params* params = nullptr;
        std::atomic<bool>* open = nullptr;
        std::atomic<int>* closeKey = nullptr;
        std::atomic<DWORD>* closedAt = nullptr; // GetTickCount() of the last closing
        bool closeHeld = false; // that key down at the last look, or at the opening

        HWND hwnd = nullptr;
        ComPtr<IDCompositionDevice> composition;
        ComPtr<IDCompositionTarget> target;
        ComPtr<IDCompositionVisual> visual;
        ComPtr<ICoreWebView2Environment3> environment;
        ComPtr<ICoreWebView2CompositionController> composite;
        ComPtr<ICoreWebView2Controller> controller;
        ComPtr<ICoreWebView2> view;

        bool pageReady = false;
        bool mouseTracked = false;
        HCURSOR cursor = LoadCursorW(nullptr, IDC_ARROW);
        RECT lastRect{};
        bool visible = false;
        DWORD retakenAt = 0;       // the front taken back when it was empty (WM_TIMER)
        bool retakeLogged = false;
        bool away = false;   // open, but the game is minimised or another program is in front
    };

    State* g_state = nullptr;

    double Scale(HWND window)
    {
        const UINT dpi = window ? GetDpiForWindow(window) : GetDpiForSystem();
        return dpi ? dpi / 96.0 : 1.0;
    }

    void SendState(State& e)
    {
        if (!e.view || !e.pageReady || !e.params->state)
            return;
        e.view->PostWebMessageAsJson(Wide(e.params->state(*e.open)).c_str());
    }

    HWND Game(State& e)
    {
        return e.params->gameWindow ? e.params->gameWindow() : nullptr;
    }

    // Over the game's client area while open, hidden otherwise or while another program is in front.
    void Place(State& e)
    {
        const HWND game = Game(e);
        const HWND front = GetForegroundWindow();
        const bool gameInFront = game && (front == game || front == e.hwnd || (!front && !e.away));
        const bool show = *e.open && gameInFront && !IsIconic(game);
        if (!show)
        {
            if (e.visible)
            {
                ShowWindow(e.hwnd, SW_HIDE);
                e.visible = false;
            }
            return;
        }
        RECT r{};
        GetClientRect(game, &r);
        MapWindowPoints(game, nullptr, reinterpret_cast<POINT*>(&r), 2);
        // A game in fullscreen puts its window "always on top" when it comes back in front, and
        // then covers the sheet: the sheet goes back above it.
        bool covered = false;
        for (HWND above = GetWindow(e.hwnd, GW_HWNDPREV); above && !covered; above = GetWindow(above, GW_HWNDPREV))
            covered = above == game;
        if (!EqualRect(&r, &e.lastRect) || !e.visible || covered)
        {
            e.lastRect = r;
            SetWindowPos(e.hwnd, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top,
                         SWP_NOACTIVATE | SWP_SHOWWINDOW);
            e.visible = true;
        }
    }

    // ------------------------------------------------------------------ the game kept going
    //
    // When the sheet takes the focus, the game is told it is no longer the active program
    // (WM_ACTIVATEAPP, WM_ACTIVATE, WM_KILLFOCUS): its music stops and a mission pauses. Those
    // messages are swallowed while the sheet is open, by sitting in front of the game window's
    // procedure (SetWindowLongPtr: none of the game's code is changed). Closed by an Alt+Tab, the
    // game is then told what it missed.

    std::atomic<bool> g_keepGameActive = false;
    WNDPROC g_gameProc = nullptr;
    HWND g_hookedGame = nullptr;

    LRESULT CALLBACK GameProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        if (g_keepGameActive && ((msg == WM_ACTIVATEAPP && wp == FALSE) ||
                                 (msg == WM_ACTIVATE && LOWORD(wp) == WA_INACTIVE) || msg == WM_KILLFOCUS))
            return 0;
        return CallWindowProcW(g_gameProc, hwnd, msg, wp, lp);
    }

    void HookGame(HWND game)
    {
        if (!game || game == g_hookedGame)
            return;
        const auto previous = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(game, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&GameProc)));
        if (previous && previous != &GameProc)
        {
            g_gameProc = previous;
            g_hookedGame = game;
        }
    }

    // ------------------------------------------------------------------ the mouse kept from the game
    //
    // Kept active, the game would still read the raw mouse wherever the cursor is: moving it
    // over the sheet would turn 47's view. While the sheet is open, the process's raw mouse input
    // is unregistered, and registered again as it was when it closes. The keyboard is left alone
    // (a key held at the opening would stay down).

    std::vector<RAWINPUTDEVICE> g_mouseRemoved;

    void RemoveMouse()
    {
        if (!g_mouseRemoved.empty())
            return;
        UINT n = 0;
        GetRegisteredRawInputDevices(nullptr, &n, sizeof(RAWINPUTDEVICE));
        std::vector<RAWINPUTDEVICE> list(n);
        if (n == 0 || GetRegisteredRawInputDevices(list.data(), &n, sizeof(RAWINPUTDEVICE)) == UINT(-1))
            return;
        for (const auto& d : list)
        {
            if (d.usUsagePage != 0x01 || d.usUsage != 0x02)
                continue;
            RAWINPUTDEVICE removal{d.usUsagePage, d.usUsage, RIDEV_REMOVE, nullptr};
            if (RegisterRawInputDevices(&removal, 1, sizeof(removal)))
                g_mouseRemoved.push_back(d);
        }
    }

    void GiveMouseBack()
    {
        for (const auto& d : g_mouseRemoved)
            RegisterRawInputDevices(&d, 1, sizeof(d));
        g_mouseRemoved.clear();
    }

    // The sheet takes the mouse and the keyboard (open, game in front), or gives them back.
    void TakeInput(State& e)
    {
        const HWND game = Game(e);
        HookGame(game);
        g_keepGameActive = g_hookedGame != nullptr;
        if (g_keepGameActive)
            RemoveMouse();
        ClipCursor(nullptr); // the game keeps the cursor inside its window
        const BOOL front = SetForegroundWindow(e.hwnd);
        SetFocus(e.hwnd);
        // what the opening gave: a sheet open but not in front looks like a frozen game
        wchar_t type[64] = {};
        const HWND now = GetForegroundWindow();
        GetClassNameW(now, type, 64);
        RouletteLog("the sheet takes the input (game window %p%s, in front: %s, front now: %ls%s, shown %s, %ldx%ld at %ld,%ld)",
                    static_cast<void*>(game), g_keepGameActive ? ", kept active" : "", front ? "yes" : "REFUSED", type,
                    now == e.hwnd ? " (the sheet)" : now == game ? " (the game)" : "", e.visible ? "yes" : "NO",
                    e.lastRect.right - e.lastRect.left, e.lastRect.bottom - e.lastRect.top, e.lastRect.left, e.lastRect.top);
        if (e.controller)
            e.controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
    }

    // Another program in front, or the game minimised, with the sheet open: the sheet stays open
    // but hides, and the game is told it lost the focus (it pauses, as it always does). When the
    // game comes back in front, the sheet shows again over it.
    void Away(State& e, bool away)
    {
        if (e.away == away)
            return;
        e.away = away;
        const HWND game = Game(e);
        {
            // which window took the front: what sends the sheet away is otherwise invisible
            const HWND front = GetForegroundWindow();
            wchar_t type[64] = {};
            GetClassNameW(front, type, 64);
            DWORD process = 0;
            GetWindowThreadProcessId(front, &process);
            RouletteLog("the sheet %s (front: %ls of process %lu%s, game %s)", away ? "steps aside" : "comes back", type,
                        process, process == GetCurrentProcessId() ? ", the game's" : "",
                        game && IsIconic(game) ? "minimised" : "shown");
        }
        if (away)
        {
            g_keepGameActive = false;
            GiveMouseBack();
            if (game && g_hookedGame == game)
                PostMessageW(game, WM_ACTIVATEAPP, FALSE, 0);
            Place(e);
        }
        else
        {
            Place(e);
            TakeInput(e);
        }
    }

    // Opens the sheet (takes the mouse and the keyboard) or closes it (hidden).
    void Toggle(State& e, bool open, bool lostFocus = false)
    {
        if (*e.open == open)
            return;
        *e.open = open;
        RouletteLog("the sheet %s%s", open ? "opens" : "closes", e.pageReady ? "" : " (page not ready yet)");
        e.away = false;
        LONG_PTR ex = GetWindowLongPtrW(e.hwnd, GWL_EXSTYLE);
        ex = open ? (ex & ~WS_EX_NOACTIVATE) : (ex | WS_EX_NOACTIVATE);
        SetWindowLongPtrW(e.hwnd, GWL_EXSTYLE, ex);
        Place(e);
        SendState(e);

        const HWND game = Game(e);
        // The key that opened it may still be down: it closes only once pressed again.
        e.closeHeld = true;
        if (open)
            TakeInput(e);
        else
        {
            *e.closedAt = GetTickCount();
            if (game && !lostFocus && GetForegroundWindow() == e.hwnd)
                SetForegroundWindow(game);
            g_keepGameActive = false;
            GiveMouseBack();
            if (lostFocus && game && g_hookedGame == game)
                PostMessageW(game, WM_ACTIVATEAPP, FALSE, 0);
        }
    }

    void PageMessage(State& e, const std::string& json)
    {
        if (json.find("\"action\":\"ready\"") != std::string::npos)
        {
            e.pageReady = true;
            SendState(e);
            return;
        }
        if (json.find("\"action\":\"close\"") != std::string::npos)
            Toggle(e, false);
        if (e.params->message)
            e.params->message(json);
    }

    void ForwardMouse(State& e, UINT message, WPARAM wp, LPARAM lp)
    {
        if (!e.composite)
            return;
        POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        UINT32 data = 0;
        auto keys = static_cast<COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS>(GET_KEYSTATE_WPARAM(wp));
        switch (message)
        {
        case WM_MOUSEWHEEL:
        case WM_MOUSEHWHEEL:
            data = UINT32(INT32(GET_WHEEL_DELTA_WPARAM(wp)));
            ScreenToClient(e.hwnd, &point); // the wheel comes in screen coordinates
            break;
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN:
            SetCapture(e.hwnd);
            break;
        case WM_LBUTTONUP:
        case WM_RBUTTONUP:
        case WM_MBUTTONUP:
            ReleaseCapture();
            break;
        case WM_MOUSEMOVE:
            if (!e.mouseTracked)
            {
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, e.hwnd, 0};
                TrackMouseEvent(&track);
                e.mouseTracked = true;
            }
            break;
        case WM_MOUSELEAVE:
            e.mouseTracked = false;
            break;
        default:
            break;
        }
        e.composite->SendMouseInput(static_cast<COREWEBVIEW2_MOUSE_EVENT_KIND>(message), keys, data, point);
    }

    LRESULT CALLBACK Procedure(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        State* e = g_state;
        if (!e)
            return DefWindowProcW(hwnd, msg, wp, lp);
        switch (msg)
        {
        case WM_ROULETTE_PUSH:
            SendState(*e);
            return 0;
        case WM_ROULETTE_OPEN:
            Toggle(*e, wp != 0);
            return 0;
        case WM_TIMER:
        {
            // The game no longer in front with the sheet open (Alt+Tab, minimised): the sheet waits,
            // hidden, and comes back with the game.
            const HWND front = GetForegroundWindow();
            const HWND game = Game(*e);
            DWORD process = 0;
            GetWindowThreadProcessId(front, &process);
            if (*e->open)
            {
                // No window in front at all (Windows sometimes leaves the front empty a few seconds
                // after the sheet took it): nobody else took it, so the sheet takes it back instead
                // of stepping aside, which left the game paused with nothing to click.
                if (!front && !e->away && game && !IsIconic(game))
                {
                    const DWORD now = GetTickCount();
                    if (now - e->retakenAt > 500)
                    {
                        e->retakenAt = now;
                        const BOOL ok = SetForegroundWindow(e->hwnd);
                        if (!e->retakeLogged)
                        {
                            e->retakeLogged = true;
                            RouletteLog("no window in front: the sheet takes it back (%s)", ok ? "done" : "refused, retried");
                        }
                    }
                }
                else if (!e->away && (process != GetCurrentProcessId() || (game && IsIconic(game))))
                    Away(*e, true);
                else if (e->away && game && !IsIconic(game) && (front == game || front == e->hwnd))
                    Away(*e, false);
                // The game took the front back while the sheet is open over it (it comes back from
                // the taskbar, or is activated a second time once restored): with the front, it also
                // takes the mouse back (DirectInput), and the sheet's clicks went to the game.
                else if (!e->away && game && front == game && !IsIconic(game))
                    TakeInput(*e);
            }
            // The close key pressed again, game or sheet in front.
            const int key = *e->closeKey;
            const bool held = key && (GetAsyncKeyState(key) & 0x8000) != 0;
            if (held && !e->closeHeld && *e->open && !e->away && (front == game || front == e->hwnd))
            {
                e->closeHeld = true;
                Toggle(*e, false);
                return 0;
            }
            e->closeHeld = held;
            Place(*e);
            return 0;
        }
        case WM_SIZE:
            if (e->controller)
            {
                RECT r{};
                GetClientRect(hwnd, &r);
                e->controller->put_Bounds(r);
            }
            return 0;
        case WM_DPICHANGED:
            if (e->controller)
            {
                ComPtr<ICoreWebView2Controller3> c3;
                if (SUCCEEDED(e->controller.As(&c3)))
                    c3->put_RasterizationScale(HIWORD(wp) / 96.0);
            }
            return 0;
        case WM_MOUSEACTIVATE:
            return *e->open ? MA_ACTIVATE : MA_NOACTIVATE;
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT)
            {
                SetCursor(e->cursor);
                return TRUE;
            }
            break;
        case WM_MOUSEMOVE:
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
        case WM_RBUTTONDBLCLK:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP:
        case WM_MBUTTONDBLCLK:
        case WM_MOUSEWHEEL:
        case WM_MOUSEHWHEEL:
        case WM_MOUSELEAVE:
            ForwardMouse(*e, msg, wp, lp);
            return 0;
        case WM_CLOSE:
            return 0; // only the game closes the window, by closing
        default:
            break;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    // ------------------------------------------------------------------ the WebView2 runtime
    //
    // Windows 11 always has it; Windows 10 gets it with Edge. When it is missing the player is
    // asked whether to install it: Microsoft's own installer (the "Evergreen Bootstrapper") is
    // downloaded and run silently.

    bool RuntimePresent()
    {
        LPWSTR version = nullptr;
        const HRESULT r = GetAvailableCoreWebView2BrowserVersionString(nullptr, &version);
        const bool present = SUCCEEDED(r) && version;
        if (version)
            CoTaskMemFree(version);
        return present;
    }

    bool InstallRuntime()
    {
#ifdef ROULETTE_NEXUS
        // The Nexus Mods build downloads nothing: Microsoft's page opens in the browser.
        ShellExecuteW(nullptr, L"open", L"https://developer.microsoft.com/microsoft-edge/webview2/", nullptr, nullptr,
                      SW_SHOWNORMAL);
        return false;
#else
        wchar_t temp[MAX_PATH] = {};
        GetTempPathW(MAX_PATH, temp);
        const std::wstring setup = std::wstring(temp) + L"MicrosoftEdgeWebview2Setup.exe";
        if (FAILED(URLDownloadToFileW(nullptr, L"https://go.microsoft.com/fwlink/p/?LinkId=2124703", setup.c_str(), 0, nullptr)))
            return false;
        SHELLEXECUTEINFOW run{sizeof(run)};
        run.fMask = SEE_MASK_NOCLOSEPROCESS;
        run.lpFile = setup.c_str();
        run.lpParameters = L"/silent /install";
        run.nShow = SW_HIDE;
        if (!ShellExecuteExW(&run) || !run.hProcess)
        {
            DeleteFileW(setup.c_str());
            return false;
        }
        WaitForSingleObject(run.hProcess, 10 * 60 * 1000);
        CloseHandle(run.hProcess);
        DeleteFileW(setup.c_str());
        return RuntimePresent();
#endif
    }

    bool CheckRuntime(const Window::Params& p)
    {
        if (RuntimePresent())
            return true;
        RouletteLog("the WebView2 runtime is missing: the player is asked whether to install it");
        if (MessageBoxW(nullptr, p.installQuestion.c_str(), L"Roulette", MB_YESNO | MB_ICONQUESTION | MB_TOPMOST | MB_SETFOREGROUND) != IDYES)
            return false;
        if (InstallRuntime())
            return true;
        MessageBoxW(nullptr, p.installFailed.c_str(), L"Roulette", MB_OK | MB_ICONWARNING | MB_TOPMOST | MB_SETFOREGROUND);
        return false;
    }

    void CreateView(State& e)
    {
        const HRESULT result = CreateCoreWebView2EnvironmentWithOptions(
            nullptr, e.params->dataFolder.c_str(), nullptr,
            Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
                [&e](HRESULT r, ICoreWebView2Environment* environment) -> HRESULT {
                    if (FAILED(r) || !environment)
                    {
                        RouletteLog("WebView2 unavailable (0x%08X)", unsigned(r));
                        return S_OK;
                    }
                    if (FAILED(environment->QueryInterface(IID_PPV_ARGS(&e.environment))))
                    {
                        RouletteLog("WebView2 too old (no visual hosting)");
                        return S_OK;
                    }
                    e.environment->CreateCoreWebView2CompositionController(
                        e.hwnd,
                        Callback<ICoreWebView2CreateCoreWebView2CompositionControllerCompletedHandler>(
                            [&e](HRESULT r2, ICoreWebView2CompositionController* composite) -> HRESULT {
                                if (FAILED(r2) || !composite)
                                {
                                    RouletteLog("the WebView2 view could not be made (0x%08X)", unsigned(r2));
                                    return S_OK;
                                }
                                e.composite = composite;
                                e.composite.As(&e.controller);
                                e.composite->put_RootVisualTarget(e.visual.Get());
                                e.composition->Commit();

                                ComPtr<ICoreWebView2Controller2> c2;
                                if (SUCCEEDED(e.controller.As(&c2)))
                                    c2->put_DefaultBackgroundColor({0, 0, 0, 0}); // transparent
                                ComPtr<ICoreWebView2Controller3> c3;
                                if (SUCCEEDED(e.controller.As(&c3)))
                                    c3->put_RasterizationScale(Scale(e.hwnd));
                                RECT bounds{};
                                GetClientRect(e.hwnd, &bounds);
                                e.controller->put_Bounds(bounds);
                                e.controller->put_IsVisible(TRUE);
                                e.controller->get_CoreWebView2(&e.view);

                                EventRegistrationToken token{};
                                e.composite->add_CursorChanged(
                                    Callback<ICoreWebView2CursorChangedEventHandler>(
                                        [&e](ICoreWebView2CompositionController* c, IUnknown*) -> HRESULT {
                                            HCURSOR cursor = nullptr;
                                            if (SUCCEEDED(c->get_Cursor(&cursor)) && cursor)
                                            {
                                                e.cursor = cursor;
                                                SetCursor(cursor);
                                            }
                                            return S_OK;
                                        }).Get(),
                                    &token);

                                ComPtr<ICoreWebView2Settings> settings;
                                e.view->get_Settings(&settings);
                                settings->put_AreDefaultContextMenusEnabled(e.params->devTools);
                                settings->put_AreDevToolsEnabled(e.params->devTools);
                                settings->put_IsStatusBarEnabled(FALSE);
                                settings->put_IsZoomControlEnabled(FALSE);
                                ComPtr<ICoreWebView2Settings3> s3;
                                if (SUCCEEDED(settings.As(&s3)))
                                    s3->put_AreBrowserAcceleratorKeysEnabled(e.params->devTools);

                                ComPtr<ICoreWebView2_3> v3;
                                if (SUCCEEDED(e.view.As(&v3)))
                                    v3->SetVirtualHostNameToFolderMapping(L"roulette.mod", e.params->uiFolder.c_str(),
                                                                         COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY_CORS);
                                e.view->AddScriptToExecuteOnDocumentCreated(L"window.ROULETTE_IN_GAME = true;", nullptr);

                                e.view->add_WebMessageReceived(
                                    Callback<ICoreWebView2WebMessageReceivedEventHandler>(
                                        [&e](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* a) -> HRESULT {
                                            LPWSTR json = nullptr;
                                            if (SUCCEEDED(a->get_WebMessageAsJson(&json)) && json)
                                            {
                                                PageMessage(e, Narrow(json));
                                                CoTaskMemFree(json);
                                            }
                                            return S_OK;
                                        }).Get(),
                                    &token);
                                e.view->add_NavigationCompleted(
                                    Callback<ICoreWebView2NavigationCompletedEventHandler>(
                                        [](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* a) -> HRESULT {
                                            BOOL ok = FALSE;
                                            a->get_IsSuccess(&ok);
                                            RouletteLog("the sheet's page %s", ok ? "loaded" : "FAILED to load");
                                            return S_OK;
                                        }).Get(),
                                    &token);
                                e.view->add_ProcessFailed(
                                    Callback<ICoreWebView2ProcessFailedEventHandler>(
                                        [](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs* a) -> HRESULT {
                                            COREWEBVIEW2_PROCESS_FAILED_KIND kind{};
                                            a->get_ProcessFailedKind(&kind);
                                            RouletteLog("a WebView2 process stopped (kind %d)", int(kind));
                                            return S_OK;
                                        }).Get(),
                                    &token);
                                e.view->Navigate(L"https://roulette.mod/index.html");
                                return S_OK;
                            }).Get());
                    return S_OK;
                }).Get());
        if (FAILED(result))
            RouletteLog("WebView2 did not start (0x%08X)", unsigned(result));
    }
}

Window::~Window()
{
    if (const HWND hwnd = m_hwnd)
        PostMessageW(hwnd, WM_QUIT, 0, 0);
    if (m_thread.joinable())
        m_thread.detach(); // the game is closing: not waited for
}

void Window::Start(Params params)
{
    m_params = std::move(params);
    m_thread = std::thread(&Window::Loop, this);
}

void Window::Push()
{
    if (const HWND hwnd = m_hwnd)
        PostMessageW(hwnd, WM_ROULETTE_PUSH, 0, 0);
}

void Window::Open(bool open)
{
    if (const HWND hwnd = m_hwnd)
        PostMessageW(hwnd, WM_ROULETTE_OPEN, open ? 1 : 0, 0);
}

void Window::Loop()
{
    // The game is not aware of the screen's scale: the sheet is, so that it stays sharp.
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)))
    {
        RouletteLog("COM unavailable: no sheet");
        return;
    }
    static State state;
    state.params = &m_params;
    state.open = &m_open;
    state.closeKey = &m_closeKey;
    state.closedAt = &m_closedAt;
    g_state = &state;

    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = Procedure;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"RouletteBMSheet";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassExW(&wc);
    state.hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP | WS_EX_NOACTIVATE, wc.lpszClassName,
                                 L"Roulette", WS_POPUP, 0, 0, 640, 480, nullptr, nullptr, wc.hInstance, nullptr);
    if (!state.hwnd)
    {
        RouletteLog("the sheet's window could not be made (%lu)", GetLastError());
        return;
    }
    // DirectComposition: the view draws into a visual, on a transparent background.
    if (FAILED(DCompositionCreateDevice2(nullptr, IID_PPV_ARGS(&state.composition))) ||
        FAILED(state.composition->CreateTargetForHwnd(state.hwnd, TRUE, &state.target)) ||
        FAILED(state.composition->CreateVisual(&state.visual)))
    {
        RouletteLog("DirectComposition unavailable: no sheet");
        return;
    }
    state.target->SetRoot(state.visual.Get());
    state.composition->Commit();
    m_hwnd = state.hwnd;

    if (CheckRuntime(m_params))
        CreateView(state);
    SetTimer(state.hwnd, TIMER, 50, nullptr);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

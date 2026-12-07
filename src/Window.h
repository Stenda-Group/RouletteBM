// The roulette's window: a WebView2 view laid over the game's window, which shows ui\index.html
// (the contract sheet). It runs on a thread of its own. The mod hands it the state as JSON when
// asked (Params::state) and receives the page's intents (Params::message); the page never draws
// anything by itself.
//
// While the sheet is open the window covers the game's client area and takes the mouse and the
// keyboard; closed, it is hidden. While another program is in front or the game is minimised it
// stays open but hidden, and shows again when the game comes back.
#pragma once

#include <windows.h>
#include <atomic>
#include <functional>
#include <string>
#include <thread>

class Window
{
public:
    struct Params
    {
        std::function<HWND()> gameWindow;              // the game's window, nullptr outside the game
        std::function<std::string(bool open)> state;   // the page's state, JSON
        std::function<void(const std::string& json)> message; // an intent of the page, JSON
        std::wstring uiFolder;    // served as https://roulette.mod/
        std::wstring dataFolder;  // WebView2's own files
        std::wstring installQuestion, installFailed; // asked when the WebView2 runtime is missing
        bool devTools = false;
    };

    ~Window();
    void Start(Params params);
    void Open(bool open);   // from any thread
    void Push();            // the state changed: sent to the page again (any thread)
    bool IsOpen() const { return m_open; }
    // A key that also closes the sheet (the one that opened it), 0 none: read from the keyboard
    // itself, since neither the game (no longer in front) nor the page is sure to get it.
    void SetCloseKey(int vk) { m_closeKey = vk; }
    // Milliseconds since the sheet was last closed (a large number if never).
    DWORD SinceClosed() const { return GetTickCount() - m_closedAt; }

private:
    void Loop();

    Params m_params;
    std::thread m_thread;
    std::atomic<HWND> m_hwnd = nullptr;
    std::atomic<bool> m_open = false;
    std::atomic<int> m_closeKey = 0;
    std::atomic<DWORD> m_closedAt = GetTickCount() - 60000;
};

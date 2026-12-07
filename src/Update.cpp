#include "Update.h"

#include <windows.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <winhttp.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <regex>
#include <thread>
#include <vector>

#include <miniz.h>

#ifndef ROULETTE_VERSION
#define ROULETTE_VERSION "0.0.0"
#endif

void RouletteLog(const char* format, ...);

namespace fs = std::filesystem;

namespace
{
    constexpr const char* RELEASES = "https://api.github.com/repos/Stenda-Group/RouletteBM/releases/latest";
    constexpr const char* PAGES = "https://github.com/Stenda-Group/RouletteBM/releases/";
    constexpr const char* DOWNLOADS = "https://github.com/Stenda-Group/RouletteBM/";
    constexpr size_t MAX_SIZE = 64u * 1024 * 1024;

    std::mutex g_lock;
    std::string g_state = "none";
    std::string g_version, g_page, g_archive, g_url, g_checksum, g_error;
    std::function<void()> g_changed;

    void Changed()
    {
        std::function<void()> f;
        {
            std::lock_guard lock(g_lock);
            f = g_changed;
        }
        if (f)
            f();
    }

    void Fail(const char* error, const std::string& detail)
    {
        RouletteLog("update: %s", detail.c_str());
        {
            std::lock_guard lock(g_lock);
            g_state = "error";
            g_error = error;
        }
        Changed();
    }

    std::wstring Wide(const std::string& s)
    {
        if (s.empty())
            return {};
        const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
        std::wstring out(n, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), out.data(), n);
        return out;
    }

    // A GET over HTTPS; WinHTTP follows the redirections (github.com to its downloads' host).
    // False unless the answer is 200.
    bool Download(const std::string& url, std::string& body, DWORD& code)
    {
        body.clear();
        code = 0;
        const std::wstring wide = Wide(url);
        URL_COMPONENTS u{sizeof(u)};
        wchar_t host[256] = {}, path[4096] = {};
        u.lpszHostName = host;
        u.dwHostNameLength = DWORD(std::size(host));
        u.lpszUrlPath = path;
        u.dwUrlPathLength = DWORD(std::size(path));
        if (!WinHttpCrackUrl(wide.c_str(), 0, 0, &u) || u.nScheme != INTERNET_SCHEME_HTTPS)
            return false;
        std::wstring request(path, u.dwUrlPathLength);
        if (u.dwExtraInfoLength)
            request += std::wstring(u.lpszExtraInfo, u.dwExtraInfoLength);

        const std::wstring agent = Wide(std::string("RouletteBM/") + ROULETTE_VERSION);
        const HINTERNET session = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
        const HINTERNET connection = session ? WinHttpConnect(session, host, u.nPort, 0) : nullptr;
        const HINTERNET handle = connection ? WinHttpOpenRequest(connection, L"GET", request.c_str(), nullptr, WINHTTP_NO_REFERER,
                                                                 WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                                            : nullptr;
        bool ok = false;
        if (handle)
        {
            DWORD timeout = 20000;
            WinHttpSetOption(handle, WINHTTP_OPTION_RECEIVE_TIMEOUT, &timeout, sizeof(timeout));
            const wchar_t* headers = L"Accept: application/vnd.github+json, application/octet-stream\r\n";
            if (WinHttpSendRequest(handle, headers, DWORD(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                WinHttpReceiveResponse(handle, nullptr))
            {
                DWORD size = sizeof(code);
                WinHttpQueryHeaders(handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                                    &code, &size, WINHTTP_NO_HEADER_INDEX);
                if (code == 200)
                {
                    ok = true;
                    DWORD available = 0;
                    while (WinHttpQueryDataAvailable(handle, &available) && available > 0)
                    {
                        const size_t start = body.size();
                        if (start + available > MAX_SIZE)
                        {
                            ok = false;
                            break;
                        }
                        body.resize(start + available);
                        DWORD read = 0;
                        if (!WinHttpReadData(handle, body.data() + start, available, &read))
                        {
                            ok = false;
                            break;
                        }
                        body.resize(start + read);
                    }
                }
            }
        }
        if (handle)
            WinHttpCloseHandle(handle);
        if (connection)
            WinHttpCloseHandle(connection);
        if (session)
            WinHttpCloseHandle(session);
        return ok && !body.empty();
    }

    std::string Sha256(const std::string& data)
    {
        BCRYPT_ALG_HANDLE algorithm = nullptr;
        BCRYPT_HASH_HANDLE hash = nullptr;
        unsigned char result[32] = {};
        const bool ok = BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 &&
                        BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) == 0 &&
                        BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())), ULONG(data.size()), 0) == 0 &&
                        BCryptFinishHash(hash, result, sizeof(result), 0) == 0;
        if (hash)
            BCryptDestroyHash(hash);
        if (algorithm)
            BCryptCloseAlgorithmProvider(algorithm, 0);
        if (!ok)
            return {};
        static const char* const hex = "0123456789abcdef";
        std::string out;
        for (const unsigned char c : result)
            out += hex[c >> 4], out += hex[c & 15];
        return out;
    }

    // The JSON string after "key": from position from on, unescaped; npos-safe. next: just past it.
    std::string JsonString(const std::string& json, const std::string& key, size_t from = 0, size_t* next = nullptr)
    {
        const std::string quoted = "\"" + key + "\"";
        size_t i = json.find(quoted, from);
        if (i == std::string::npos)
        {
            if (next)
                *next = std::string::npos;
            return {};
        }
        i += quoted.size();
        while (i < json.size() && (json[i] == ' ' || json[i] == ':' || json[i] == '\n' || json[i] == '\r' || json[i] == '\t'))
            ++i;
        std::string out;
        if (i >= json.size() || json[i] != '"')
        {
            if (next)
                *next = i;
            return {};
        }
        for (++i; i < json.size() && json[i] != '"'; ++i)
        {
            if (json[i] != '\\' || i + 1 >= json.size())
            {
                out += json[i];
                continue;
            }
            const char e = json[++i];
            if (e == 'n')
                out += '\n';
            else if (e == 'r')
                out += '\r';
            else if (e == 't')
                out += '\t';
            else if (e == 'u' && i + 4 < json.size())
            {
                unsigned cp = unsigned(std::strtoul(json.substr(i + 1, 4).c_str(), nullptr, 16));
                i += 4;
                // A surrogate pair: the second half follows.
                if (cp >= 0xD800 && cp < 0xDC00 && i + 6 < json.size() && json[i + 1] == '\\' && json[i + 2] == 'u')
                {
                    const unsigned low = unsigned(std::strtoul(json.substr(i + 3, 4).c_str(), nullptr, 16));
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                    i += 6;
                }
                if (cp < 0x80)
                    out += char(cp);
                else if (cp < 0x800)
                    out += char(0xC0 | (cp >> 6)), out += char(0x80 | (cp & 0x3F));
                else if (cp < 0x10000)
                    out += char(0xE0 | (cp >> 12)), out += char(0x80 | ((cp >> 6) & 0x3F)), out += char(0x80 | (cp & 0x3F));
                else
                    out += char(0xF0 | (cp >> 18)), out += char(0x80 | ((cp >> 12) & 0x3F)),
                        out += char(0x80 | ((cp >> 6) & 0x3F)), out += char(0x80 | (cp & 0x3F));
            }
            else
                out += e;
        }
        if (next)
            *next = i + 1;
        return out;
    }

    // This DLL, and the mod's folder beside it (Requiem\mods\RouletteBM.dll, Requiem\mods\RouletteBM).
    fs::path ThisDll()
    {
        HMODULE module = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&ThisDll), &module);
        wchar_t path[MAX_PATH] = {};
        GetModuleFileNameW(module, path, MAX_PATH);
        return fs::path(path);
    }
    fs::path ModsFolder() { return ThisDll().parent_path(); }

    bool Write(const fs::path& file, const void* bytes, size_t size)
    {
        std::error_code e;
        fs::create_directories(file.parent_path(), e);
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out.write(static_cast<const char*>(bytes), std::streamsize(size));
        return bool(out);
    }

    // Puts a DLL that may be loaded in place: the current one goes to ".old".
    bool PutDll(const fs::path& target, const void* bytes, size_t size)
    {
        std::error_code e;
        const fs::path fresh = target.wstring() + L".new";
        const fs::path old = target.wstring() + L".old";
        if (!Write(fresh, bytes, size))
            return false;
        if (fs::exists(target, e))
        {
            // An ".old" of an update installed earlier in the same game is still loaded and
            // cannot be deleted; the target, then, is not loaded.
            fs::remove(old, e);
            if (fs::exists(old, e))
            {
                if (!DeleteFileW(target.c_str()))
                    return false;
            }
            else if (!MoveFileExW(target.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING))
                return false;
        }
        if (MoveFileExW(fresh.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING))
            return true;
        MoveFileExW(old.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING); // failed: the old one back
        return false;
    }

    void Installation()
    {
        std::string url, checksum, version, archive;
        {
            std::lock_guard lock(g_lock);
            url = g_url;
            checksum = g_checksum;
            version = g_version;
            archive = g_archive;
        }
        std::string zip;
        DWORD code = 0;
        if (!Download(url, zip, code))
            return Fail("network", "archive not downloaded (HTTP " + std::to_string(code) + ")");
        if (Sha256(zip) != checksum)
            return Fail("checksum", "the SHA-256 of " + archive + " is not the one of the notes");

        mz_zip_archive z{};
        if (!mz_zip_reader_init_mem(&z, zip.data(), zip.size(), 0))
            return Fail("archive", "archive unreadable");
        struct File
        {
            std::string path;
            std::vector<char> bytes;
        };
        std::vector<File> files;
        bool ok = true;
        for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&z) && ok; ++i)
        {
            if (mz_zip_reader_is_file_a_directory(&z, i))
                continue;
            char name[1024] = {};
            mz_zip_reader_get_filename(&z, i, name, sizeof(name));
            const std::string path = Update::AcceptedPath(name);
            if (path.empty())
                continue;
            size_t size = 0;
            void* p = mz_zip_reader_extract_to_heap(&z, i, &size, 0);
            if (!p)
            {
                ok = false;
                break;
            }
            files.push_back({path, std::vector<char>(static_cast<char*>(p), static_cast<char*>(p) + size)});
            mz_free(p);
        }
        mz_zip_reader_end(&z);
        const auto dll = std::find_if(files.begin(), files.end(), [](const File& f) { return f.path == "RouletteBM.dll"; });
        if (!ok || dll == files.end())
            return Fail("archive", "archive incomplete");

        // The rest waits in update\, with the version expected: only that version's DLL puts it in place.
        std::error_code e;
        const fs::path waiting = ModsFolder() / L"RouletteBM" / L"update";
        fs::remove_all(waiting, e);
        for (const File& f : files)
        {
            if (&f == &*dll)
                continue;
            const std::string under = f.path.substr(std::string("RouletteBM/").size());
            if (!Write(waiting / fs::path(Wide(under)), f.bytes.data(), f.bytes.size()))
            {
                fs::remove_all(waiting, e);
                return Fail("write", "cannot write into update\\");
            }
        }
        if (!Write(waiting / L"VERSION", version.data(), version.size()))
        {
            fs::remove_all(waiting, e);
            return Fail("write", "cannot write into update\\");
        }
        // The DLL last.
        if (!PutDll(ThisDll(), dll->bytes.data(), dll->bytes.size()))
        {
            fs::remove_all(waiting, e);
            return Fail("write", "cannot replace RouletteBM.dll");
        }
        RouletteLog("update: v%s installed (%u files), in use the next time the game starts", version.c_str(),
                    unsigned(files.size()));
        {
            std::lock_guard lock(g_lock);
            g_state = "installed";
        }
        Changed();
    }

    void Checking()
    {
        std::string body;
        DWORD code = 0;
        if (!Download(RELEASES, body, code))
        {
            RouletteLog("update: latest release not read (HTTP %lu)", code);
            return;
        }
        const std::string tag = JsonString(body, "tag_name");
        if (!Update::Newer(tag, ROULETTE_VERSION))
        {
            RouletteLog("update: up to date (latest release: %s)", tag.empty() ? "?" : tag.c_str());
            return;
        }
        const std::string version = tag.substr(!tag.empty() && tag[0] == 'v' ? 1 : 0);
        const std::string archive = "roulettebm-v" + version + ".zip";
        // The archive's address, among the assets' downloads.
        std::string url;
        for (size_t at = 0; at != std::string::npos;)
        {
            const std::string each = JsonString(body, "browser_download_url", at, &at);
            if (each.size() > archive.size() && each.compare(each.size() - archive.size() - 1, std::string::npos, "/" + archive) == 0)
                url = each;
        }
        if (url.rfind(DOWNLOADS, 0) != 0)
            url.clear();
        std::string page = JsonString(body, "html_url");
        if (page.rfind(PAGES, 0) != 0)
            page = PAGES;
        const std::string checksum = Update::ChecksumFromNotes(JsonString(body, "body"), archive);
        {
            std::lock_guard lock(g_lock);
            g_version = version;
            g_page = page;
            g_archive = archive;
            g_url = url;
            g_checksum = checksum;
            g_state = "available";
        }
        RouletteLog("update: v%s available (this one: v%s)%s", version.c_str(), ROULETTE_VERSION,
                    url.empty() || checksum.empty() ? ", no archive to check: the page only" : "");
        Changed();
    }

    std::vector<int> Numbers(const std::string& s)
    {
        std::vector<int> v;
        int n = -1;
        for (const char c : s)
        {
            if (c >= '0' && c <= '9')
                n = (n < 0 ? 0 : n * 10) + (c - '0');
            else if (c == '.')
            {
                v.push_back(std::max(n, 0));
                n = -1;
            }
            else if (c == 'v' && v.empty() && n < 0)
                continue;
            else
                break;
        }
        if (n >= 0)
            v.push_back(n);
        return v;
    }

    std::string Json(const std::string& s)
    {
        std::string out = "\"";
        for (const char c : s)
        {
            if (c == '"' || c == '\\')
                out += '\\';
            if (static_cast<unsigned char>(c) >= 0x20)
                out += c;
        }
        return out + "\"";
    }
}

bool Update::Newer(const std::string& remote, const std::string& local)
{
    std::vector<int> a = Numbers(remote), b = Numbers(local);
    if (a.empty() || b.empty())
        return false;
    const size_t n = std::max(a.size(), b.size());
    a.resize(n, 0);
    b.resize(n, 0);
    return a > b;
}

std::string Update::ChecksumFromNotes(const std::string& notes, const std::string& archive)
{
    const size_t i = notes.find("`" + archive + "`");
    if (i == std::string::npos)
        return {};
    const std::string after = notes.substr(i, 200);
    static const std::regex sum("SHA-256 `([0-9a-f]{64})`");
    std::smatch m;
    return std::regex_search(after, m, sum) ? m[1].str() : std::string();
}

std::string Update::AcceptedPath(const std::string& name)
{
    std::string s = name;
    std::replace(s.begin(), s.end(), '\\', '/');
    const std::string root = "Requiem/mods/";
    if (s.rfind(root, 0) != 0)
        return {};
    s = s.substr(root.size());
    if (s.empty() || s.find(':') != std::string::npos || s[0] == '/')
        return {};
    for (size_t from = 0; from <= s.size();)
    {
        const size_t to = std::min(s.find('/', from), s.size());
        const std::string part = s.substr(from, to - from);
        if (part.empty() || part == "." || part == "..")
            return {};
        from = to + 1;
    }
    if (s == "RouletteBM.dll" || (s.rfind("RouletteBM/", 0) == 0 && s.size() > 11))
        return s;
    return {};
}

void Update::ApplyPending(const std::wstring& modFolder)
{
    std::error_code e;
    const fs::path mod = modFolder;
    const fs::path waiting = mod / L"update";
    // The DLL replaced the previous time is no longer loaded.
    fs::remove(ThisDll().wstring() + L".old", e);
    if (!fs::is_directory(waiting, e))
        return;
    std::string version;
    {
        std::ifstream f(waiting / L"VERSION", std::ios::binary);
        std::getline(f, version);
    }
    if (version != ROULETTE_VERSION)
    {
        RouletteLog("update waiting (v%s) dropped: this DLL is v%s", version.c_str(), ROULETTE_VERSION);
        fs::remove_all(waiting, e);
        return;
    }
    int moved = 0, failed = 0;
    for (auto it = fs::recursive_directory_iterator(waiting, e); it != fs::recursive_directory_iterator(); it.increment(e))
    {
        if (e)
            break;
        if (!it->is_regular_file(e) || it->path().filename() == L"VERSION")
            continue;
        const fs::path target = mod / fs::relative(it->path(), waiting, e);
        fs::create_directories(target.parent_path(), e);
        if (MoveFileExW(it->path().c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED))
            ++moved;
        else
            ++failed;
    }
    fs::remove_all(waiting, e);
    RouletteLog("update v%s put in place: %d files, %d failed", version.c_str(), moved, failed);
}

void Update::Check(std::function<void()> changed)
{
    {
        std::lock_guard lock(g_lock);
        g_changed = std::move(changed);
    }
    std::thread([] {
        std::this_thread::sleep_for(std::chrono::seconds(5));
        Checking();
    }).detach();
}

void Update::Install()
{
    {
        std::lock_guard lock(g_lock);
        if (g_state != "available" && g_state != "error")
            return;
        if (g_url.empty() || g_checksum.empty())
        {
            g_state = "error";
            g_error = "checksum";
            return;
        }
        g_state = "downloading";
        g_error.clear();
    }
    Changed();
    std::thread(Installation).detach();
}

void Update::OpenPage()
{
    std::string page;
    {
        std::lock_guard lock(g_lock);
        page = g_page.empty() ? std::string(PAGES) : g_page;
    }
    ShellExecuteW(nullptr, L"open", Wide(page).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

std::string Update::StateJson()
{
    std::lock_guard lock(g_lock);
    return "{\"state\":" + Json(g_state) + ",\"version\":" + Json(g_version) + ",\"current\":" + Json(ROULETTE_VERSION) +
           ",\"error\":" + Json(g_error) + "}";
}

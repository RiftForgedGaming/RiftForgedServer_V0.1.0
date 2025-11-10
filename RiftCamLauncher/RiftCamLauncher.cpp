// RiftAdminLauncher_Win32.cpp
// Minimal Admin/Spectator Launcher for RiftCam (pure Win32) + PNG logo via GDI+
// Build: MSVC /std:c++20
// Link : winhttp.lib; ws2_32.lib; shell32.lib; ole32.lib; comctl32.lib; Gdiplus.lib; Shlwapi.lib
//
// Notes:
// - Any user can run it, but only admins will be provisioned the binary (no client-side admin checks here).
// - Uses the same Accounts/Redeem endpoints. Saves separate config under LocalAppData\RiftForged\launcher_config_admin.json
// - Defaults to launching "RiftCam.exe" with extra args "--viewer" (editable in UI).
// - Place RiftAdmin_Logo.png next to the EXE (falls back to RiftForged_Logo.png if missing).

#define _CRT_SECURE_NO_WARNINGS
#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#  define NOMINMAX
#endif

#include <windows.h>
#include <winhttp.h>
#include <ws2tcpip.h>
#include <shlobj.h>
#include <knownfolders.h>
#include <commctrl.h>
#include <gdiplus.h>
#include <shlwapi.h>

#include <cstdio>
#include <cstdint>
#include <cstdarg>
#include <string>
#include <vector>
#include <fstream>
#include <sstream>
#include <chrono>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "Ws2_32.lib")
#pragma comment(lib, "Shell32.lib")
#pragma comment(lib, "Ole32.lib")
#pragma comment(lib, "Comctl32.lib")
#pragma comment(lib, "Gdiplus.lib")
#pragma comment(lib, "Shlwapi.lib")

using namespace Gdiplus;

// ==================== util ====================
static inline uint64_t now_ms() {
    using clock = std::chrono::steady_clock;
    static const auto t0 = clock::now();
    return (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(clock::now() - t0).count();
}
static std::wstring s2w(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w; w.resize(n ? n - 1 : 0);
    if (n) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}
static std::string w2s(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, 0, 0);
    std::string s; s.resize(n ? n - 1 : 0);
    if (n) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n, 0, 0);
    return s;
}

// ==================== logging (EDIT control) ====================
static HWND g_hwndLog = nullptr;
static CRITICAL_SECTION g_logCs;

static void AppendLog(const char* fmt, ...) {
    char buf[4096];
    va_list ap; va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    char line[4200];
    std::snprintf(line, sizeof(line), "[%8llums] %s\r\n", (unsigned long long)now_ms(), buf);

    if (!g_hwndLog) return;
    EnterCriticalSection(&g_logCs);
    SendMessageA(g_hwndLog, EM_SETSEL, (WPARAM)-1, (LPARAM)-1);
    SendMessageA(g_hwndLog, EM_REPLACESEL, FALSE, (LPARAM)line);
    int len = GetWindowTextLengthA(g_hwndLog);
    if (len > 200000) {
        SendMessageA(g_hwndLog, EM_SETSEL, 0, len - 150000);
        SendMessageA(g_hwndLog, EM_REPLACESEL, FALSE, (LPARAM)"");
    }
    LeaveCriticalSection(&g_logCs);
}

// ==================== tiny JSON helpers ====================
static std::string jsonGetString(const std::string& js, const char* key) {
    std::string pat = std::string("\"") + key + "\":";
    size_t p = js.find(pat);
    if (p == std::string::npos) return {};
    p += pat.size();
    while (p < js.size() && isspace((unsigned char)js[p])) ++p;
    if (p >= js.size()) return {};
    if (js[p] == '"') {
        ++p; std::string out;
        while (p < js.size()) {
            char c = js[p++];
            if (c == '\\' && p < js.size()) { out.push_back(js[p++]); }
            else if (c == '"') break;
            else out.push_back(c);
        }
        return out;
    }
    return {};
}
static bool jsonGetUint(const std::string& js, const char* key, unsigned& out) {
    std::string pat = std::string("\"") + key + "\":";
    size_t p = js.find(pat);
    if (p == std::string::npos) return false;
    p += pat.size();
    while (p < js.size() && isspace((unsigned char)js[p])) ++p;
    if (p >= js.size()) return false;
    char* end = nullptr;
    unsigned v = (unsigned)strtoul(js.c_str() + p, &end, 10);
    if (end == js.c_str() + p) return false;
    out = v; return true;
}

// ==================== HTTP + URL ====================
struct Url { bool https{ true }; std::wstring host; INTERNET_PORT port{ 443 }; std::wstring path{ L"/" }; };
static Url parseUrl(const std::wstring& u) {
    Url out; std::wstring s = u; size_t pos = 0;
    if (s.rfind(L"http://", 0) == 0) { out.https = false; out.port = 80; pos = 7; }
    else if (s.rfind(L"https://", 0) == 0) { out.https = true; out.port = 443; pos = 8; }
    size_t slash = s.find(L'/', pos);
    std::wstring hostport = (slash == std::wstring::npos) ? s.substr(pos) : s.substr(pos, slash - pos);
    if (slash != std::wstring::npos) out.path = s.substr(slash);
    size_t colon = hostport.find(L':');
    if (colon == std::wstring::npos) out.host = hostport;
    else { out.host = hostport.substr(0, colon); out.port = (INTERNET_PORT)std::stoi(hostport.substr(colon + 1)); }
    if (out.path.empty()) out.path = L"/";
    return out;
}
static bool https_post_json(const Url& url, const std::string& body, std::string& out) {
    out.clear();
    HINTERNET hSess = WinHttpOpen(L"RiftAdminLauncher/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSess) return false;
    HINTERNET hConn = WinHttpConnect(hSess, url.host.c_str(), url.port, 0);
    if (!hConn) { WinHttpCloseHandle(hSess); return false; }
    DWORD flags = url.https ? (WINHTTP_FLAG_SECURE | WINHTTP_FLAG_REFRESH) : WINHTTP_FLAG_REFRESH;
    HINTERNET hReq = WinHttpOpenRequest(hConn, L"POST", url.path.c_str(), nullptr, WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hReq) { WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSess); return false; }
    LPCWSTR hdr = L"Content-Type: application/json\r\n";
    BOOL ok = WinHttpSendRequest(hReq, hdr, (DWORD)-1, (LPVOID)body.data(), (DWORD)body.size(),
        (DWORD)body.size(), 0);
    if (!ok) { WinHttpCloseHandle(hReq); WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSess); return false; }
    if (!WinHttpReceiveResponse(hReq, nullptr)) { WinHttpCloseHandle(hReq); WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSess); return false; }
    for (;;) {
        DWORD avail = 0; if (!WinHttpQueryDataAvailable(hReq, &avail)) break;
        if (!avail) break;
        std::string chunk; chunk.resize(avail);
        DWORD rd = 0; if (!WinHttpReadData(hReq, chunk.data(), avail, &rd)) break;
        out.append(chunk.data(), rd);
    }
    WinHttpCloseHandle(hReq); WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSess);
    return true;
}

// ==================== spawn ====================
static bool spawnViewer(const std::string& exe, const std::string& host, uint16_t port, const std::string& sessionGuid, const std::string& extraArgs) {
    std::string cmd = "\"" + exe + "\" --host=" + host + " --port=" + std::to_string(port) +
        " --session=" + sessionGuid;
    if (!extraArgs.empty()) {
        cmd.append(" ").append(extraArgs);
    }
    STARTUPINFOA si{ sizeof(si) }; PROCESS_INFORMATION pi{};
    std::vector<char> buf(cmd.begin(), cmd.end()); buf.push_back('\0');
    AppendLog("[spawn] %s", cmd.c_str());
    BOOL ok = CreateProcessA(nullptr, buf.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi);
    if (!ok) AppendLog("[spawn] CreateProcess failed GLE=%lu", GetLastError());
    if (ok) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }
    return !!ok;
}

// ==================== config ====================
struct Config {
    std::string email;
    std::string host = "155.138.129.238";
    uint16_t    port = 10101;
    std::string viewerExe = "RiftCam.exe";
    std::string viewerArgs = "--viewer";
    std::wstring accountsUrl = L"https://accounts.riftforged.org/auth/login";
    std::wstring redeemUrl = L"https://accounts.riftforged.org/redeem";
};
static std::wstring GetCfgPath() {
    PWSTR wpath = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &wpath))) {
        out = std::wstring(wpath) + L"\\RiftForged\\launcher_config_admin.json";
    }
    if (wpath) CoTaskMemFree(wpath);
    return out;
}
static void SaveConfig(const Config& c) {
    auto path = GetCfgPath();
    auto dir = path.substr(0, path.find_last_of(L"\\"));
    CreateDirectoryW(dir.c_str(), nullptr);
    std::ofstream f(path, std::ios::binary);
    if (!f) return;
    f << "{\n";
    f << "  \"email\":\"" << c.email << "\",\n";
    f << "  \"host\":\"" << c.host << "\",\n";
    f << "  \"port\":" << c.port << ",\n";
    f << "  \"viewerExe\":\"" << c.viewerExe << "\",\n";
    f << "  \"viewerArgs\":\"" << c.viewerArgs << "\",\n";
    f << "  \"accountsUrl\":\"" << w2s(c.accountsUrl) << "\",\n";
    f << "  \"redeemUrl\":\"" << w2s(c.redeemUrl) << "\"\n";
    f << "}\n";
}
static void LoadConfig(Config& c) {
    auto path = GetCfgPath();
    std::ifstream f(path, std::ios::binary);
    if (!f) return;
    std::string js((std::istreambuf_iterator<char>(f)), {});
    auto getS = [&](const char* k) { return jsonGetString(js, k); };
    std::string s;
    s = getS("email");       if (!s.empty()) c.email = s;
    s = getS("host");        if (!s.empty()) c.host = s;
    unsigned p; if (jsonGetUint(js, "port", p)) c.port = (uint16_t)p;
    s = getS("viewerExe");   if (!s.empty()) c.viewerExe = s;
    s = getS("viewerArgs");  if (!s.empty()) c.viewerArgs = s;
    s = getS("accountsUrl"); if (!s.empty()) c.accountsUrl = s2w(s);
    s = getS("redeemUrl");   if (!s.empty()) c.redeemUrl = s2w(s);
}

// ==================== UI state ====================
static Config g_cfg;
static HWND g_hEmail, g_hPass, g_hHost, g_hPort, g_hExe, g_hArgs, g_hAccUrl, g_hRedeem;
static std::string g_sessionId;
static bool g_busy = false;

// GDI+ logo
static ULONG_PTR g_gdiplusToken = 0;
static Image* g_logo = nullptr;
static const wchar_t* kLogoAdmin = L"RiftAdmin_Logo.png";
static const wchar_t* kLogoFallback = L"RiftForged_Logo.png";

// text helpers
static std::string GetTextA(HWND h) {
    int len = GetWindowTextLengthW(h);
    std::wstring w; w.resize(len);
    GetWindowTextW(h, w.data(), len + 1);
    return w2s(w);
}
static void SetTextA(HWND h, const std::string& s) {
    std::wstring w = s2w(s);
    SetWindowTextW(h, w.c_str());
}

// ==================== workers ====================
static DWORD WINAPI LoginThread(LPVOID) {
    g_busy = true;
    std::string email = GetTextA(g_hEmail);
    std::string pass = GetTextA(g_hPass);
    std::wstring accW; accW.resize(1024);
    GetWindowTextW(g_hAccUrl, accW.data(), 1024); accW.resize(wcslen(accW.c_str()));

    g_cfg.email = email;
    Url url = parseUrl(accW);
    std::string req = std::string("{\"email\":\"") + email + "\",\"password\":\"" + pass + "\"}";
    std::string resp;
    AppendLog("[auth] POST %S", url.path.c_str());
    if (!https_post_json(url, req, resp)) {
        AppendLog("[auth] request failed");
        g_busy = false; return 0;
    }
    AppendLog("[auth] response: %s", resp.c_str());
    std::string sid = jsonGetString(resp, "sessionId");
    if (sid.empty()) sid = jsonGetString(resp, "session_guid");
    if (sid.empty()) {
        AppendLog("[auth] no session in response");
        g_busy = false; return 0;
    }
    g_sessionId = sid;

    // Optional: host/port override
    unsigned p; std::string rhost = jsonGetString(resp, "host");
    if (!rhost.empty()) { SetTextA(g_hHost, rhost); }
    if (jsonGetUint(resp, "port", p)) { SetTextA(g_hPort, std::to_string(p)); }

    AppendLog("[auth] signed in");
    g_busy = false;
    return 0;
}
static DWORD WINAPI RedeemThread(LPVOID) {
    std::string key = GetTextA(g_hRedeem);
    if (key.empty()) { AppendLog("[redeem] empty key"); return 0; }
    if (g_sessionId.empty()) { AppendLog("[redeem] sign in first"); return 0; }
    Url url = parseUrl(g_cfg.redeemUrl);
    std::string req = std::string("{\"key_code\":\"") + key + "\",\"session\":\"" + g_sessionId + "\"}";
    std::string resp;
    AppendLog("[redeem] POST %S", url.path.c_str());
    if (!https_post_json(url, req, resp)) {
        AppendLog("[redeem] request failed");
        return 0;
    }
    AppendLog("[redeem] response: %s", resp.c_str());
    return 0;
}

// ==================== UI helpers ====================
enum : int {
    ID_EMAIL = 100, ID_PASS, ID_HOST, ID_PORT, ID_EXE, ID_ARGS, ID_ACCURL, ID_LOG,
    ID_BTN_LOGIN = 200, ID_BTN_LAUNCH, ID_BTN_SAVE, ID_BTN_REDEEM, ID_REDEEM
};
static void CreateLabel(HWND parent, int x, int y, int w, int h, const wchar_t* txt) {
    CreateWindowW(L"STATIC", txt, WS_CHILD | WS_VISIBLE, x, y, w, h, parent, nullptr, GetModuleHandle(nullptr), nullptr);
}
static HWND CreateEdit(HWND parent, int id, int x, int y, int w, int h, bool password = false) {
    DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_LEFT | ES_AUTOHSCROLL;
    if (password) style |= ES_PASSWORD;
    return CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", style, x, y, w, h, parent, (HMENU)(INT_PTR)id, GetModuleHandle(nullptr), nullptr);
}
static HWND CreateButton(HWND parent, int id, int x, int y, int w, int h, const wchar_t* txt) {
    return CreateWindowW(L"BUTTON", txt, WS_CHILD | WS_VISIBLE | WS_TABSTOP, x, y, w, h, parent, (HMENU)(INT_PTR)id, GetModuleHandle(nullptr), nullptr);
}
static void LoadInitialToControls(HWND) {
    LoadConfig(g_cfg);
    SetTextA(g_hEmail, g_cfg.email);
    SetTextA(g_hHost, g_cfg.host);
    SetTextA(g_hPort, std::to_string(g_cfg.port));
    SetTextA(g_hExe, g_cfg.viewerExe);
    SetTextA(g_hArgs, g_cfg.viewerArgs);
    SetWindowTextW(g_hAccUrl, g_cfg.accountsUrl.c_str());
}
static Gdiplus::Image* LoadLogoNearExePreferAdmin() {
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    PathRemoveFileSpecW(exePath);
    wchar_t fullA[MAX_PATH]; PathCombineW(fullA, exePath, kLogoAdmin);
    Image* imgA = new Image(fullA);
    if (imgA->GetLastStatus() == Ok) return imgA;
    delete imgA;
    wchar_t fullB[MAX_PATH]; PathCombineW(fullB, exePath, kLogoFallback);
    Image* imgB = new Image(fullB);
    if (imgB->GetLastStatus() == Ok) return imgB;
    delete imgB; return nullptr;
}

// ==================== WndProc ====================
static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE: {
        InitializeCriticalSection(&g_logCs);
        InitCommonControls();

        // GDI+ init + logo
        GdiplusStartupInput gi;
        if (GdiplusStartup(&g_gdiplusToken, &gi, nullptr) == Ok) {
            g_logo = LoadLogoNearExePreferAdmin();
        }

        // layout
        int x = 12, y = 12, w1 = 120, ew = 420, row = 26;

        CreateLabel(hwnd, x, y, w1, 20, L"Email:");
        g_hEmail = CreateEdit(hwnd, ID_EMAIL, x + w1, y, ew, 22); y += row;

        CreateLabel(hwnd, x, y, w1, 20, L"Password:");
        g_hPass = CreateEdit(hwnd, ID_PASS, x + w1, y, ew, 22, true); y += row + 4;

        CreateLabel(hwnd, x, y, w1, 20, L"Host:");
        g_hHost = CreateEdit(hwnd, ID_HOST, x + w1, y, 240, 22);
        CreateLabel(hwnd, x + w1 + 250, y + 3, 40, 20, L"Port:");
        g_hPort = CreateEdit(hwnd, ID_PORT, x + w1 + 290, y, 80, 22); y += row;

        CreateLabel(hwnd, x, y, w1, 20, L"Viewer EXE:");
        g_hExe = CreateEdit(hwnd, ID_EXE, x + w1, y, ew, 22); y += row;

        CreateLabel(hwnd, x, y, w1, 20, L"Extra Args:");
        g_hArgs = CreateEdit(hwnd, ID_ARGS, x + w1, y, ew, 22); y += row;

        CreateLabel(hwnd, x, y, w1, 20, L"Accounts URL:");
        g_hAccUrl = CreateEdit(hwnd, ID_ACCURL, x + w1, y, ew, 22); y += row + 4;

        CreateLabel(hwnd, x, y, w1, 20, L"Redeem key:");
        g_hRedeem = CreateEdit(hwnd, ID_REDEEM, x + w1, y, 260, 22);
        CreateButton(hwnd, ID_BTN_REDEEM, x + w1 + 270, y - 1, 90, 24, L"Redeem"); y += row + 2;

        CreateButton(hwnd, ID_BTN_LOGIN, x, y, 120, 28, L"Sign in");
        CreateButton(hwnd, ID_BTN_SAVE, x + 130, y, 140, 28, L"Save Settings");
        CreateButton(hwnd, ID_BTN_LAUNCH, x + 280, y, 180, 28, L"LAUNCH CAMERA"); y += row + 6;

        // logs
        CreateLabel(hwnd, x, y, w1, 20, L"Logs:");
        g_hwndLog = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL |
            ES_LEFT | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY,
            x, y + 16, 760, 300, hwnd, (HMENU)(INT_PTR)ID_LOG, GetModuleHandle(nullptr), nullptr);

        LoadInitialToControls(hwnd);
        break;
    }
    case WM_COMMAND: {
        int id = LOWORD(wParam);
        if (id == ID_BTN_SAVE) {
            g_cfg.email = GetTextA(g_hEmail);
            g_cfg.host = GetTextA(g_hHost);
            g_cfg.port = (uint16_t)atoi(GetTextA(g_hPort).c_str());
            g_cfg.viewerExe = GetTextA(g_hExe);
            g_cfg.viewerArgs = GetTextA(g_hArgs);
            wchar_t accBuf[1024]; GetWindowTextW(g_hAccUrl, accBuf, 1024); g_cfg.accountsUrl = accBuf;
            SaveConfig(g_cfg);
            AppendLog("[cfg] saved");
        }
        else if (id == ID_BTN_LOGIN) {
            if (!g_busy) CloseHandle(CreateThread(nullptr, 0, LoginThread, nullptr, 0, nullptr));
        }
        else if (id == ID_BTN_REDEEM) {
            CloseHandle(CreateThread(nullptr, 0, RedeemThread, nullptr, 0, nullptr));
        }
        else if (id == ID_BTN_LAUNCH) {
            if (g_sessionId.empty()) { AppendLog("[launch] sign in first"); break; }
            std::string exe = GetTextA(g_hExe);
            std::string host = GetTextA(g_hHost);
            uint16_t port = (uint16_t)atoi(GetTextA(g_hPort).c_str());
            std::string args = GetTextA(g_hArgs);
            if (!spawnViewer(exe, host, port, g_sessionId, args))
                AppendLog("[launch] failed to spawn viewer");
        }
        break;
    }
    case WM_SIZE: {
        RECT rc; GetClientRect(hwnd, &rc);
        int left = 12, right = rc.right - 12, bottom = rc.bottom - 12;
        int logTop = 12 + 26 /*email*/ + 26 /*pass*/ + 4 +
            26 /*host/port*/ + 26 /*exe*/ + 26 /*args*/ +
            26 /*acc*/ + 4 +
            26 /*redeem*/ + 2 +
            28 /*buttons*/ + 6 + 16 /*"Logs:" label*/;
        if (g_hwndLog) MoveWindow(g_hwndLog, left, logTop, right - left, std::max(100, bottom - logTop), TRUE);
        InvalidateRect(hwnd, nullptr, TRUE);
        break;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        FillRect(hdc, &ps.rcPaint, (HBRUSH)(COLOR_WINDOW + 1));
        if (g_logo) {
            Graphics g(hdc);
            g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
            UINT lw = g_logo->GetWidth();
            UINT lh = g_logo->GetHeight();
            RECT rc; GetClientRect(hwnd, &rc);
            const int margin = 10;
            int maxW = 180, maxH = 180;
            double sx = (double)maxW / (double)lw;
            double sy = (double)maxH / (double)lh;
            double s = std::min(1.0, std::min(sx, sy));
            int w = (int)(lw * s), h = (int)(lh * s);
            int x = rc.right - w - margin;
            int y = margin;
            g.DrawImage(g_logo, x, y, w, h);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_DESTROY:
        if (g_logo) { delete g_logo; g_logo = nullptr; }
        if (g_gdiplusToken) { GdiplusShutdown(g_gdiplusToken); g_gdiplusToken = 0; }
        DeleteCriticalSection(&g_logCs);
        PostQuitMessage(0);
        break;
    }
    return DefWindowProc(hwnd, msg, wParam, lParam);
}

// ==================== entry ====================
int APIENTRY wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int nShow) {
    if (wchar_t* env = _wgetenv(L"RFA_ACCOUNTS_URL")) g_cfg.accountsUrl = env;

    WNDCLASSW wc{}; wc.lpfnWndProc = WndProc; wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW); wc.lpszClassName = L"RiftAdminLauncherWnd";
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClassW(&wc);

    HWND hwnd = CreateWindowW(wc.lpszClassName, L"RiftAdmin Launcher — RiftCam",
        WS_OVERLAPPEDWINDOW | WS_VISIBLE,
        CW_USEDEFAULT, CW_USEDEFAULT, 860, 680,
        nullptr, nullptr, hInst, nullptr);
    ShowWindow(hwnd, nShow);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

// Optional console forwarder if building /SUBSYSTEM:CONSOLE
// extern "C" int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int);
int main() { return wWinMain(GetModuleHandleW(nullptr), nullptr, GetCommandLineW(), SW_SHOWDEFAULT); }

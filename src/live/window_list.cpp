#include <windows.h>
#include <dwmapi.h>

#include <algorithm>
#include <cctype>

#include "garlyfg/live.hpp"
#include "live/overlay_presenter.hpp"

namespace gfg {

namespace {

std::string narrow(const wchar_t* w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string s(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

std::string processName(DWORD pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return {};
    wchar_t path[MAX_PATH];
    DWORD len = MAX_PATH;
    std::string name;
    if (QueryFullProcessImageNameW(h, 0, path, &len)) {
        const wchar_t* base = path;
        for (const wchar_t* p = path; *p; ++p)
            if (*p == L'\\' || *p == L'/') base = p + 1;
        name = narrow(base);
    }
    CloseHandle(h);
    return name;
}

// Minimized windows are listed too (with minimized = true): a game minimized while GarlyFG starts was simply missing
// from the list. Game mode waits until such a window is restored.
bool isCapturable(HWND w) {
    if (!IsWindowVisible(w)) return false;
    if (GetAncestor(w, GA_ROOT) != w) return false;
    const LONG_PTR ex = GetWindowLongPtrW(w, GWL_EXSTYLE);
    if (ex & WS_EX_TOOLWINDOW) return false;
    if (GetWindowTextLengthW(w) == 0) return false;
    BOOL cloaked = FALSE;
    if (SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return false;
    wchar_t cls[64];
    GetClassNameW(w, cls, 64);
    if (wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0 || wcscmp(cls, L"Shell_TrayWnd") == 0) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId()) return false;
    return true;
}

BOOL CALLBACK enumProc(HWND w, LPARAM lp) {
    auto* list = reinterpret_cast<std::vector<CaptureWindowInfo>*>(lp);
    if (!isCapturable(w)) return TRUE;
    const bool minimized = IsIconic(w) != FALSE;
    RECT r = live::visibleWindowBounds(w);
    if (minimized) {
        // A minimized window's bounds are its title bar (146x28); the restored size is what the user knows.
        WINDOWPLACEMENT wp{};
        wp.length = sizeof(wp);
        if (GetWindowPlacement(w, &wp)) r = wp.rcNormalPosition;
    }
    const int width = r.right - r.left, height = r.bottom - r.top;
    if (width < 100 || height < 100) return TRUE;
    wchar_t title[256];
    GetWindowTextW(w, title, 256);
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    CaptureWindowInfo info;
    info.hwnd = reinterpret_cast<uintptr_t>(w);
    info.title = narrow(title);
    info.process = processName(pid);
    info.width = width;
    info.height = height;
    info.minimized = minimized;
    list->push_back(std::move(info));
    return TRUE;
}

std::string lowerAscii(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

}  // namespace

std::string windowProcessName(uintptr_t hwnd) {
    DWORD pid = 0;
    GetWindowThreadProcessId(reinterpret_cast<HWND>(hwnd), &pid);
    return pid ? processName(pid) : std::string();
}

uintptr_t foregroundWindow() { return reinterpret_cast<uintptr_t>(GetForegroundWindow()); }

CaptureWindowInfo windowInfo(uintptr_t hwnd) {
    CaptureWindowInfo info;
    HWND w = reinterpret_cast<HWND>(hwnd);
    if (!IsWindow(w)) return info;
    info.hwnd = hwnd;
    wchar_t title[256] = {};
    GetWindowTextW(w, title, 256);
    info.title = narrow(title);
    info.process = windowProcessName(hwnd);
    RECT r{};
    GetClientRect(w, &r);
    info.width = r.right - r.left;
    info.height = r.bottom - r.top;
    return info;
}

std::vector<CaptureWindowInfo> listCaptureWindows() {
    std::vector<CaptureWindowInfo> list;
    EnumWindows(enumProc, reinterpret_cast<LPARAM>(&list));
    return list;
}

CaptureWindowInfo findCaptureWindow(const std::string& needle) {
    const std::string n = lowerAscii(needle);
    // A visible match first: the same title may also belong to a minimized window.
    CaptureWindowInfo minimizedMatch;
    for (const auto& w : listCaptureWindows()) {
        if (lowerAscii(w.title).find(n) == std::string::npos && lowerAscii(w.process).find(n) == std::string::npos) continue;
        if (!w.minimized) return w;
        if (!minimizedMatch.hwnd) minimizedMatch = w;
    }
    return minimizedMatch;
}

}  // namespace gfg

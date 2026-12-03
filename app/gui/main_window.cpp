#include "gui/main_window.hpp"

#include <dwmapi.h>
#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <thread>

#include "diagnostics.hpp"
#include "live/counter_renderer.hpp"
#include "texts.hpp"

namespace gfg::gui {

namespace {
constexpr float kHeaderH = 60.0f;
constexpr float kSidebarW = 228.0f;
constexpr float kStatusH = 30.0f;
constexpr wchar_t kClassName[] = L"GarlyFGMainWindow";

struct PageInfo {
    const char* name;
    wchar_t icon;
};
constexpr PageInfo kPages[] = {
    {"Oyun Modu", icons::kGame}, {"Ayarlar", icons::kSettings},   {"Profiller", icons::kProfiles},
    {"Telemetri", icons::kDemo}, {"Sistem", icons::kSystem}, {"Günlük", icons::kLog},
};

// Fonts offered for the FPS counter (only the installed ones are listed).
const wchar_t* const kCounterFonts[] = {L"Bahnschrift", L"Segoe UI", L"Segoe UI Variable Display", L"Cascadia Mono",
                                        L"Consolas", L"Arial", L"Verdana", L"Tahoma", L"Trebuchet MS", L"Calibri",
                                        L"Impact", L"Franklin Gothic Medium", L"Lucida Console"};

std::vector<std::string> installedCounterFonts() {
    std::vector<std::string> out;
    Microsoft::WRL::ComPtr<IDWriteFactory> dw;
    Microsoft::WRL::ComPtr<IDWriteFontCollection> fc;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(dw.GetAddressOf()))) ||
        FAILED(dw->GetSystemFontCollection(&fc, FALSE)))
        return {"Bahnschrift", "Segoe UI"};
    for (const wchar_t* f : kCounterFonts) {
        UINT32 i = 0;
        BOOL exists = FALSE;
        fc->FindFamilyName(f, &i, &exists);
        if (exists) {
            const int n = WideCharToMultiByte(CP_UTF8, 0, f, -1, nullptr, 0, nullptr, nullptr);
            std::string u(static_cast<size_t>(n > 0 ? n - 1 : 0), '\0');
            WideCharToMultiByte(CP_UTF8, 0, f, -1, u.data(), n, nullptr, nullptr);
            out.push_back(u);
        }
    }
    return out;
}

}  // namespace

MainWindow::~MainWindow() = default;

MainWindow::MainWindow(app::App& app) : app_(app) {
    counterPreview_ = std::make_unique<live::CounterRenderer>();
    fonts_ = installedCounterFonts();
    if (app_.consumeFirstRun()) page_ = Page::System;  // first start: setup hints
#if defined(GARLYFG_HAS_LIVE)
    app_.refreshWindows();
    if (app_.suggestedWindow() >= 0) pickHwnd_ = app_.windows()[app_.suggestedWindow()].hwnd;
    if (app_.hints().refreshHz <= 0) app_.refreshHints();  // started with options: not queried yet
    lastWindowScan_ = nowSeconds();
    app_.refreshProfiles();
#endif
}

void MainWindow::setPage(Page p) {
    if (p == page_) return;
    page_ = p;
    profDeleteArmed_ = false;
#if defined(GARLYFG_HAS_LIVE)
    if (p == Page::Game) {
        app_.refreshWindows();
        lastWindowScan_ = nowSeconds();
    }
    if (p == Page::Profiles) app_.refreshProfiles();
#endif
    if (p == Page::Log) ui_.scrollToEnd("scroll.log");
    if (p == Page::System && !inventoryRead_) {
        inventory_ = app::querySystemInventory();
        inventoryRead_ = true;
    }
}

void MainWindow::openPath(const std::string& path) {
    ShellExecuteW(hwnd_, L"open", widen(path).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// ---------------------------------------------------------------------------------------------------------------
// Window and message loop
// ---------------------------------------------------------------------------------------------------------------

LRESULT CALLBACK MainWindow::wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        static_cast<MainWindow*>(cs->lpCreateParams)->hwnd_ = hwnd;
    }
    auto* self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) return DefWindowProcW(hwnd, msg, wp, lp);
    return self->handle(msg, wp, lp);
}

LRESULT MainWindow::handle(UINT msg, WPARAM wp, LPARAM lp) {
    const float s = g_.scale();
    switch (msg) {
        case WM_SIZE:
            g_.resize(LOWORD(lp), HIWORD(lp));
            viewW_ = LOWORD(lp) / s;
            viewH_ = HIWORD(lp) / s;
            dirty_ = true;
            if (wp != SIZE_MINIMIZED) frame();  // live resize keeps the content drawn
            return 0;
        case WM_DPICHANGED: {
            g_.setDpi(static_cast<float>(HIWORD(wp)));
            const RECT* r = reinterpret_cast<const RECT*>(lp);
            SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_GETMINMAXINFO: {
            auto* mm = reinterpret_cast<MINMAXINFO*>(lp);
            mm->ptMinTrackSize.x = static_cast<LONG>(1000 * s);
            mm->ptMinTrackSize.y = static_cast<LONG>(660 * s);
            return 0;
        }
        case WM_MOUSEMOVE: {
            input_.mx = GET_X_LPARAM(lp) / s;
            input_.my = GET_Y_LPARAM(lp) / s;
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
            TrackMouseEvent(&tme);
            dirty_ = true;
            return 0;
        }
        case WM_MOUSELEAVE:
            input_.mx = input_.my = -1;
            dirty_ = true;
            return 0;
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK:
            input_.mx = GET_X_LPARAM(lp) / s;
            input_.my = GET_Y_LPARAM(lp) / s;
            input_.down = input_.pressed = true;
            input_.doubleClick = msg == WM_LBUTTONDBLCLK;
            SetCapture(hwnd_);
            frame();  // every press gets its own frame
            return 0;
        case WM_LBUTTONUP:
            input_.mx = GET_X_LPARAM(lp) / s;
            input_.my = GET_Y_LPARAM(lp) / s;
            input_.down = false;
            input_.released = true;
            ReleaseCapture();
            frame();
            return 0;
        case WM_MOUSEWHEEL:
            input_.wheel += GET_WHEEL_DELTA_WPARAM(wp) / static_cast<float>(WHEEL_DELTA);
            frame();
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) input_.escape = true;
            if (wp == VK_F5) {
#if defined(GARLYFG_HAS_LIVE)
                app_.refreshWindows();
                app_.refreshProfiles();
#endif
            }
            if (wp == VK_TAB && GetKeyState(VK_CONTROL) < 0) {
                const int n = static_cast<int>(Page::Count);
                const int d = GetKeyState(VK_SHIFT) < 0 ? n - 1 : 1;
                setPage(static_cast<Page>((static_cast<int>(page_) + d) % n));
            }
            dirty_ = true;
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                SetCursor(LoadCursorW(nullptr, ui_.wantHand() ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(hwnd_, &ps);
            EndPaint(hwnd_, &ps);
            frame();
            return 0;
        }
        case WM_CLOSE:
            DestroyWindow(hwnd_);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default: break;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

double MainWindow::nextTimeout() const {
    // A few updates a second for the numbers (and the app's background work: hotkeys, auto start, test game).
    return app_.liveRunning() ? 0.25 : 0.5;
}

void MainWindow::sample(double now) {
#if defined(GARLYFG_HAS_LIVE)
    if (!app_.liveRunning()) return;
    const LiveStats st = app_.liveStats();
    const size_t before = telemetry_.samples().size();
    const app::Option& m = app_.options()[app::kMultiplier];
    const app::Option& q = app_.options()[app::kQuality];
    telemetry_.update(now, st, st.target.empty() ? app_.liveTitle() : st.target,
                      m.values[m.index] + " · " + q.values[q.index] + " · " + st.captureApi + " · " + st.device);
    if (telemetry_.samples().size() != before) dirty_ = true;
#else
    (void)now;
#endif
}

int MainWindow::run(int showCmd) {
    const HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{sizeof(wc)};
    wc.style = CS_DBLCLKS | CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &MainWindow::wndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hIconSm = wc.hIcon;
    wc.hbrBackground = CreateSolidBrush(RGB(0x12, 0x12, 0x12));
    wc.lpszClassName = kClassName;
    RegisterClassExW(&wc);

    // Initial size: 1320x840 DIPs at the primary monitor's DPI, clamped to the work area.
    const UINT dpi = GetDpiForSystem();
    const float sc = dpi / 96.0f;
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const int w = std::min(static_cast<int>(1320 * sc), static_cast<int>(work.right - work.left));
    const int h = std::min(static_cast<int>(840 * sc), static_cast<int>(work.bottom - work.top));
    const int x = work.left + (work.right - work.left - w) / 2, y = work.top + (work.bottom - work.top - h) / 2;
    const std::wstring caption0 = widen("GarlyFG " GARLYFG_VERSION_STRING);
    hwnd_ = CreateWindowExW(0, kClassName, caption0.c_str(), WS_OVERLAPPEDWINDOW, x, y, w, h,
                            nullptr, nullptr, inst, this);
    if (!hwnd_) return 1;

    // Dark title bar in the palette's colours (Windows 11; ignored where unsupported).
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd_, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
    const COLORREF caption = RGB(0x0B, 0x0B, 0x0B), border = RGB(0x2A, 0x2A, 0x2A), title = RGB(0xED, 0xED, 0xED);
    DwmSetWindowAttribute(hwnd_, 35 /* DWMWA_CAPTION_COLOR */, &caption, sizeof(caption));
    DwmSetWindowAttribute(hwnd_, 34 /* DWMWA_BORDER_COLOR */, &border, sizeof(border));
    DwmSetWindowAttribute(hwnd_, 36 /* DWMWA_TEXT_COLOR */, &title, sizeof(title));

    const float wdpi = static_cast<float>(GetDpiForWindow(hwnd_));
    if (!g_.ok() || !g_.attach(hwnd_, wdpi)) {
        MessageBoxW(hwnd_, L"Direct2D başlatılamadı.", L"GarlyFG", MB_ICONERROR);
        return 1;
    }
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    viewW_ = rc.right / g_.scale();
    viewH_ = rc.bottom / g_.scale();
    ShowWindow(hwnd_, showCmd);
    UpdateWindow(hwnd_);

    double lastFrame = 0, lastTick = 0;
    for (;;) {
        const double timeout = nextTimeout();
        // Mouse moves only mark the window dirty; the redraw waits for the frame cap. A 1000 Hz mouse used to redraw
        // the window hundreds of times a second, which took GPU time from the game and made game mode's latency jump.
        const double minInterval = app_.liveRunning() ? 1.0 / 30.0 : 1.0 / 60.0;
        const double now0 = nowSeconds();
        double wait = std::max(0.0, lastFrame + timeout - now0);
        if (dirty_) wait = std::min(wait, std::max(0.0, lastDraw_ + minInterval - now0));
        MsgWaitForMultipleObjectsEx(0, nullptr, static_cast<DWORD>(std::ceil(wait * 1000.0)), QS_ALLINPUT,
                                    MWMO_INPUTAVAILABLE);
        MSG msg;
        bool quit = false;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) quit = true;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (quit) break;
        const double now = nowSeconds();
        if (now - lastTick >= 0.01) {  // also capped: tick reads game mode's statistics under its lock
            lastTick = now;
            app_.tick(now);
            sample(now);
        }
#if defined(GARLYFG_HAS_LIVE)
        if (page_ == Page::Game && !app_.liveRunning() && now - lastWindowScan_ > 3.0) {
            lastWindowScan_ = now;
            app_.refreshWindows();
            dirty_ = true;
        }
#endif
        if (now - lastFrame >= timeout) {
            dirty_ = true;
            lastFrame = now;
        }
        if (dirty_ && !IsIconic(hwnd_) && now - lastDraw_ >= minInterval) frame();
    }
    return 0;
}

void MainWindow::frame() {
    dirty_ = false;
    lastDraw_ = nowSeconds();
    if (hwnd_ && g_.occluded()) return;
    if (!g_.begin()) return;
    g_.clear(theme::kBg);
    ui_.beginFrame(input_, viewW_, viewH_);
    const float bodyH = viewH_ - kHeaderH - kStatusH;
    drawHeader({0, 0, viewW_, kHeaderH});
    drawSidebar({0, kHeaderH, kSidebarW, bodyH});
    const RectF content{kSidebarW, kHeaderH, viewW_ - kSidebarW, bodyH};
    const std::string scrollId = "scroll.page" + std::to_string(static_cast<int>(page_));
    const float off = ui_.beginScroll(scrollId, content);
    const RectF inner{content.x + 28.0f, content.y + 22.0f - off, content.w - 56.0f, content.h - 44.0f};
    float bottom = inner.y;
    switch (page_) {
        case Page::Game: bottom = pageGame(inner); break;
        case Page::Settings: bottom = pageSettings(inner); break;
        case Page::Profiles: bottom = pageProfiles(inner); break;
        case Page::Telemetry: bottom = pageTelemetry(inner); break;
        case Page::System: bottom = pageSystem(inner); break;
        case Page::Log: bottom = pageLog(inner); break;
        default: break;
    }
    ui_.endScroll(bottom + 22.0f + off - content.y);
    drawStatusBar({0, viewH_ - kStatusH, viewW_, kStatusH});
    ui_.endFrame();
    g_.end();
    input_.pressed = input_.released = input_.doubleClick = input_.escape = false;
    input_.wheel = 0;
    if (ui_.wantRedraw()) dirty_ = true;
}

bool MainWindow::screenshot(Page page, int widthDip, int heightDip, const std::wstring& pngPath) {
    if (!g_.createOffscreen(widthDip, heightDip, 1.0f)) return false;
    viewW_ = static_cast<float>(widthDip);
    viewH_ = static_cast<float>(heightDip);
    setPage(page);
    for (int i = 0; i < 3; ++i) frame();  // settle scroll extents / layout
    return g_.savePng(pngPath);
}

// ---------------------------------------------------------------------------------------------------------------
// Window chrome: header, sidebar, status bar
// ---------------------------------------------------------------------------------------------------------------

void MainWindow::drawHeader(const RectF& r) {
    g_.fill(r, theme::kSidebar);
    g_.fill({r.x, r.bottom() - 1.0f, r.w, 1.0f}, theme::kBorder);
    // Logo: a red slanted mark, then GARLY in white and FG in red.
    const float lx = r.x + 22.0f, cy = r.y + r.h * 0.5f;
    for (int i = 0; i < 3; ++i) {
        const float x0 = lx + i * 7.0f;
        g_.line(x0 + 8.0f, cy - 11.0f, x0, cy + 11.0f, theme::kAccent, 3.5f, 1.0f - i * 0.28f);
    }
    TextStyle logo;
    logo.face = Face::Heading;
    logo.size = 24.0f;
    logo.weight = 700;
    float x = lx + 34.0f;
    const float w1 = g_.measure("GARLY", logo);
    g_.text("GARLY", {x, r.y, w1 + 2, r.h}, logo);
    logo.color = theme::kAccent;
    const float w2 = g_.measure("FG", logo);
    g_.text("FG", {x + w1, r.y, w2 + 2, r.h}, logo);
    TextStyle sub;
    sub.size = 12.0f;
    sub.color = theme::kMuted;
    g_.text("EVRENSEL FRAME GENERATION  ·  v" GARLYFG_VERSION_STRING, {x + w1 + w2 + 18.0f, r.y + 2, 360.0f, r.h}, sub);

    // State pill on the right.
    std::string state = "BEKLEMEDE";
    Rgb bg = theme::kInput, fg = theme::kDim;
    if (app_.liveRunning()) {
        state = "OYUN MODU ÇALIŞIYOR";
        bg = theme::kAccent;
        fg = theme::kWhite;
    }
    TextStyle ps;
    ps.size = 12.0f;
    ps.weight = 700;
    ps.color = fg;
    const float pw = g_.measure(state, ps) + 40.0f;
    const RectF pill{r.right() - pw - 22.0f, cy - 15.0f, pw, 30.0f};
    g_.fillRound(pill, 15.0f, bg);
    g_.circle(pill.x + 16.0f, cy, 4.5f, fg);
    g_.text(state, {pill.x + 27.0f, pill.y, pw - 30.0f, pill.h}, ps);
}

void MainWindow::drawSidebar(const RectF& r) {
    g_.fill(r, theme::kSidebar);
    g_.fill({r.right() - 1.0f, r.y, 1.0f, r.h}, theme::kBorder);
    float y = r.y + 16.0f;
    TextStyle cap;
    cap.size = 11.0f;
    cap.weight = 700;
    cap.color = theme::kMuted;
    g_.text("MENÜ", {r.x + 24.0f, y, r.w - 48.0f, 18.0f}, cap);
    y += 26.0f;
    for (int i = 0; i < static_cast<int>(Page::Count); ++i) {
        const RectF item{r.x + 12.0f, y, r.w - 24.0f, 42.0f};
        const bool sel = static_cast<int>(page_) == i;
        const bool over = ui_.hover(item);
        if (sel) {
            g_.fillRound(item, 5.0f, theme::kAccent, 0.13f);
            g_.fillRound({item.x, item.y + 9.0f, 3.0f, item.h - 18.0f}, 1.5f, theme::kAccent);
        } else if (over) {
            g_.fillRound(item, 5.0f, theme::kInputHover, 0.8f);
        }
        if (ui_.clicked("nav" + std::to_string(i), item)) setPage(static_cast<Page>(i));
        g_.icon(kPages[i].icon, {item.x + 14.0f, item.y, 22.0f, item.h}, 16.0f,
                sel ? theme::kAccent : (over ? theme::kText : theme::kDim));
        TextStyle t;
        t.size = 14.0f;
        t.weight = sel ? 600 : 400;
        t.color = sel ? theme::kWhite : (over ? theme::kText : theme::kDim);
        g_.text(kPages[i].name, {item.x + 46.0f, item.y, item.w - 56.0f, item.h}, t);
        // Live indicator next to the game page.
        if (i == static_cast<int>(Page::Game) && app_.liveRunning())
            g_.circle(item.right() - 16.0f, item.y + item.h * 0.5f, 4.0f, theme::kAccent);
        y += 46.0f;
    }

    // Shortcuts that work while the game is in front.
    float sy = std::max(y + 24.0f, r.bottom() - 150.0f);
    if (sy + 130.0f > r.bottom()) return;
    g_.fill({r.x + 24.0f, sy, r.w - 48.0f, 1.0f}, theme::kBorder);
    sy += 16.0f;
    g_.text("OYUNDAYKEN", {r.x + 24.0f, sy, r.w - 48.0f, 18.0f}, cap);
    sy += 26.0f;
    struct Hk {
        std::string key;
        const char* what;
        bool ok;
    };
#if defined(GARLYFG_HAS_LIVE)
    std::vector<Hk> keys;
    const char* what[3] = {"Frame Gen aç/kapat", "çarpanı değiştir", "sayacı gizle"};
    for (int i = 0; i < 3; ++i)
        if (!app_.hotkeyName(i).empty()) keys.push_back({app_.hotkeyName(i), what[i], app_.hotkeyRegistered(i)});
#else
    const std::vector<Hk> keys = {{"Ctrl+Alt+G", "yalnız D3D11 ile", false}};
#endif
    for (const Hk& k : keys) {
        TextStyle ks;
        ks.size = 11.0f;
        ks.weight = 600;
        ks.color = k.ok ? theme::kText : theme::kMuted;
        ks.align = Align::Center;
        const float kw = g_.measure(k.key, ks) + 12.0f;
        const RectF cap2{r.x + 24.0f, sy, kw, 22.0f};
        g_.fillRound(cap2, 3.0f, theme::kInput);
        g_.strokeRound(cap2, 3.0f, theme::kBorder);
        g_.text(k.key, cap2, ks);
        TextStyle ds;
        ds.size = 12.0f;
        ds.color = k.ok ? theme::kDim : theme::kMuted;
        g_.text(k.ok ? k.what : "başka programda", {cap2.right() + 8.0f, sy, r.right() - cap2.right() - 20.0f, 22.0f},
                ds);
        sy += 30.0f;
    }
}

void MainWindow::drawStatusBar(const RectF& r) {
    g_.fill(r, theme::kSidebar);
    g_.fill({r.x, r.y, r.w, 1.0f}, theme::kBorder);
    const auto lines = app_.logLines(1);
    if (!lines.empty()) {
        const Rgb c = logLineColor(lines.back());
        const wchar_t ic = c == theme::kBad ? icons::kCancel : (c == theme::kWarn ? icons::kWarning : icons::kInfo);
        g_.icon(ic, {r.x + 14.0f, r.y, 18.0f, r.h}, 12.0f, c == theme::kDim ? theme::kMuted : c);
        TextStyle t;
        t.size = 12.0f;
        t.color = c == theme::kDim ? theme::kDim : c;
        g_.text(lines.back(), {r.x + 40.0f, r.y, r.w - 420.0f, r.h}, t);
    }
    std::string gpu = app_.adapters().empty() ? std::string("GPU yok · CPU") : app_.adapters().front().name;
    if (app_.adapters().size() > 1) gpu += " +" + std::to_string(app_.adapters().size() - 1);
    TextStyle t;
    t.size = 12.0f;
    t.color = theme::kMuted;
    t.align = Align::Right;
    g_.text(gpu, {r.right() - 380.0f, r.y, 330.0f, r.h}, t);
    g_.icon(icons::kGpu, {r.right() - 40.0f, r.y, 20.0f, r.h}, 12.0f, theme::kMuted);
}

// ---------------------------------------------------------------------------------------------------------------
// Shared page elements
// ---------------------------------------------------------------------------------------------------------------

void MainWindow::pageTitle(const RectF& r, const std::string& title, const std::string& subtitle) {
    TextStyle t;
    t.face = Face::Heading;
    t.size = 26.0f;
    t.weight = 700;
    g_.text(title, {r.x, r.y, r.w, 34.0f}, t);
    TextStyle s;
    s.size = 13.0f;
    s.color = theme::kDim;
    g_.text(subtitle, {r.x, r.y + 36.0f, r.w, 20.0f}, s);
}

void MainWindow::statTile(const RectF& r, const std::string& label, const std::string& value, const std::string& unit,
                          Rgb valueColor) {
    ui_.card(r);
    g_.fill({r.x, r.y + 14.0f, 3.0f, r.h - 28.0f}, valueColor == theme::kText ? theme::kBorder : valueColor);
    TextStyle l;
    l.size = 11.0f;
    l.weight = 700;
    l.color = theme::kMuted;
    g_.text(label, {r.x + 18.0f, r.y + 12.0f, r.w - 30.0f, 18.0f}, l);
    TextStyle v;
    v.face = Face::Heading;
    v.size = 34.0f;
    v.weight = 600;
    v.color = valueColor;
    const float vw = g_.measure(value, v);
    g_.text(value, {r.x + 16.0f, r.y + 30.0f, r.w - 30.0f, 46.0f}, v);
    TextStyle u;
    u.size = 13.0f;
    u.color = theme::kDim;
    g_.text(unit, {r.x + 22.0f + vw, r.y + 44.0f, std::max(10.0f, r.w - vw - 36.0f), 26.0f}, u);
}

void MainWindow::kv(float x, float& y, float w, const std::string& key, const std::string& value, Rgb color) {
    const float keyW = std::min(150.0f, w * 0.36f);
    TextStyle k;
    k.size = 13.0f;
    k.color = theme::kMuted;
    g_.text(key, {x, y, keyW, 26.0f}, k);
    TextStyle v;
    v.size = 13.0f;
    v.color = color;
    g_.text(value, {x + keyW, y, w - keyW, 26.0f}, v);
    y += 26.0f;
}

void MainWindow::graph(const RectF& r, const std::string& title, const std::vector<std::vector<float>>& series,
                       const std::vector<Rgb>& colors, const std::vector<std::string>& names, float maxValue,
                       const std::string& unit, float budgetLine, int capacity) {
    ui_.card(r, title, icons::kChart);
    // Legend, top right.
    TextStyle lg;
    lg.size = 12.0f;
    lg.color = theme::kDim;
    float lx = r.right() - 16.0f;
    for (size_t i = series.size(); i-- > 0;) {
        const std::string label = names[i] + (series[i].empty() ? std::string() : " " + app::fmt("%.1f", series[i].back()));
        const float w = g_.measure(label, lg);
        lx -= w;
        g_.text(label, {lx, r.y + 12.0f, w + 2.0f, 20.0f}, lg);
        lx -= 16.0f;
        g_.fillRound({lx, r.y + 19.0f, 10.0f, 6.0f}, 2.0f, colors[i]);
        lx -= 14.0f;
    }
    const RectF area{r.x + 52.0f, r.y + 46.0f, r.w - 68.0f, r.h - 62.0f};
    // Grid with four labelled lines.
    TextStyle ax;
    ax.size = 11.0f;
    ax.color = theme::kMuted;
    ax.align = Align::Right;
    for (int i = 0; i <= 4; ++i) {
        const float yy = area.bottom() - area.h * i / 4.0f;
        g_.line(area.x, yy, area.right(), yy, theme::kBorder, 1.0f, i == 0 ? 1.0f : 0.6f);
        g_.text(app::fmt("%.0f", maxValue * i / 4.0f), {r.x + 4.0f, yy - 9.0f, 40.0f, 18.0f}, ax);
    }
    // Unit after the title.
    TextStyle ts;
    ts.face = Face::Heading;
    ts.size = 14.0f;
    ts.weight = 600;
    TextStyle us;
    us.size = 12.0f;
    us.color = theme::kMuted;
    g_.text(unit, {r.x + 48.0f + g_.measure(title, ts), r.y + 12.0f, 80.0f, 20.0f}, us);
    if (budgetLine > 0.0f && budgetLine < maxValue) {
        const float yy = area.bottom() - area.h * budgetLine / maxValue;
        g_.line(area.x, yy, area.right(), yy, theme::kWarn, 1.0f, 0.7f);
    }
    g_.pushClip(area.inset(-2.0f));
    for (size_t i = 0; i < series.size(); ++i) {
        g_.chart(series[i], capacity, area, maxValue, colors[i], 2.0f, i + 1 == series.size());
    }
    g_.popClip();
    if (series.empty() || series[0].size() < 2) {
        TextStyle e;
        e.size = 12.0f;
        e.color = theme::kMuted;
        e.align = Align::Center;
        g_.text("veri bekleniyor…", area, e);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Entry points
// ---------------------------------------------------------------------------------------------------------------

}  // namespace gfg::gui

namespace gfg::app {

int runInteractive(const CliOptions& cli) {
    // One window per user session: a second garlyfg.exe brings the first one to the front and exits (two copies
    // registered the same shortcuts and could start two game mode sessions on one game).
    HANDLE instance = CreateMutexW(nullptr, FALSE, L"Local\\GarlyFG.Arayuz");
    if (instance && GetLastError() == ERROR_ALREADY_EXISTS) {
        for (int i = 0; i < 20; ++i) {  // the first copy may still be creating its window
            if (HWND other = FindWindowW(L"GarlyFGMainWindow", nullptr)) {
                if (IsIconic(other)) ShowWindow(other, SW_RESTORE);
                SetForegroundWindow(other);
                break;
            }
            Sleep(100);
        }
        CloseHandle(instance);
        return 0;
    }
    App app(cli, !cli.anyArgs);  // plain `garlyfg` restores the saved settings
    gui::MainWindow win(app);
    return win.run(SW_SHOWDEFAULT);
}

// Runs the application without a window for ~2 s with the demo, then saves a screenshot of every page
// (%TEMP%/garlyfg_ui/*.png) and prints a short summary.
int runUiTest(const CliOptions& cli) {
    App app(cli);
    app.setPreviewSize(640, 360);
    app.startDemo();
    const double start = nowSeconds();
    while (nowSeconds() - start < 2.0) {
        app.tick(nowSeconds());
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    const DemoStats st = app.demo().stats();
    const char* tmp = std::getenv("TEMP");
    const std::filesystem::path dir = std::filesystem::path(tmp ? tmp : ".") / "garlyfg_ui";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    gui::MainWindow win(app);
    const char* names[] = {"oyun_modu", "ayarlar", "profiller", "telemetri", "sistem", "gunluk"};
    int saved = 0;
    for (int p = 0; p < static_cast<int>(gui::Page::Count); ++p) {
        const std::filesystem::path png = dir / (std::string(names[p]) + ".png");
        if (win.screenshot(static_cast<gui::Page>(p), 1320, 840, png.wstring())) {
            ++saved;
            std::cout << "ekran görüntüsü: " << png.string() << "\n";
        }
    }
#if defined(GARLYFG_HAS_LIVE)
    // If fg_testwindow (or --capture METİN) is open, also exercise game mode and its page.
    const CaptureWindowInfo tw = findCaptureWindow(cli.capture.empty() ? "GarlyFG Test" : cli.capture);
    if (tw.hwnd) {
        app.startLive(tw.hwnd, tw.title);
        const double t0 = nowSeconds();
        const double runFor = cli.seconds > 0 ? cli.seconds : 3.0;
        while (nowSeconds() - t0 < runFor) {
            app.tick(nowSeconds());
            win.sample(nowSeconds());
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        for (const auto& [page, name] : {std::pair{gui::Page::Game, "oyun_modu_canli.png"},
                                         std::pair{gui::Page::Telemetry, "telemetri_canli.png"}}) {
            const std::filesystem::path png = dir / name;
            if (win.screenshot(page, 1320, 840, png.wstring())) std::cout << "ekran görüntüsü: " << png.string() << "\n";
        }
        const LiveStats ls = app.liveStats();
        std::cout << "oyun modu: " << ls.status << " · gerçek " << ls.captureFps << " FPS · çıkış " << ls.outputFps
                  << " FPS\n";
        app.stopLive();
    }
#endif
    app.demo().stop();
    std::cout << "ui-test: " << st.realFrames << txt::kGercekKareIslendiBackend << st.backendName << " · " << saved
              << " sayfa çizildi\n";
    return st.realFrames > 1 && st.error.empty() && saved == static_cast<int>(gui::Page::Count) ? 0 : 1;
}

}  // namespace gfg::app

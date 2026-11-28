// fg_testwindow - a stand-in "game": a window that plays a synthetic scene at a fixed
// (optionally jittery) frame rate. Use it to test live mode without a real game:
//
//   fg_testwindow [--fps 30] [--scene objects|pan|rotate|fast|scenecut|veryfast|hudalpha|fade] [--res 1280x720]
//                 [--jitter 0.0] [--seconds 0] [--flash N --flash-log FILE]
//   --flash N: every N-th frame is pure white; its present time (QPC seconds) is appended to FILE.
//              fg_latency matches these with what appears on screen (end-to-end latency).
//   --flash-patch: only a 64x64 white square in the centre flashes (the frame is not a scene cut, so
//              GarlyFG keeps interpolating / extrapolating and the latency of each mode is measured).
//   garlyfg --capture "GarlyFG Test" -m 2

#include <algorithm>
#include <cstring>
#include <windows.h>
#include <timeapi.h>

#include <random>
#include <thread>

#include "tool_common.hpp"

using namespace gfg;

namespace {

bool g_quit = false;

LRESULT CALLBACK wndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CLOSE: g_quit = true; DestroyWindow(h); return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
        case WM_KEYDOWN: if (wp == VK_ESCAPE) { g_quit = true; DestroyWindow(h); } return 0;
        default: return DefWindowProcW(h, msg, wp, lp);
    }
}

void waitUntil(double t) {
    for (;;) {
        const double d = t - nowSeconds();
        if (d <= 0) return;
        if (d > 0.002) Sleep(static_cast<DWORD>((d - 0.0015) * 1000));
        else std::this_thread::yield();
    }
}

}  // namespace

int main(int argc, char** argv) {
    tools::initConsole();
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    tools::Args args(argc, argv);
    if (args.has("help") || args.has("h")) {
        std::printf("fg_testwindow [--fps 30] [--scene objects|pan|rotate|fast|scenecut|veryfast|hudalpha|fade] [--res 1280x720]\n"
                    "              [--jitter 0.0] [--seconds 0] [--flash N --flash-log FILE [--flash-patch]] [--tiny]\n"
                    "  --flash-patch: tüm kare yerine ortada 64x64 beyaz kare (sahne kesmesi sayılmaz, modların gecikmesi ölçülür)\n"
                    "  --tiny: sabit resim, yalnız 6x6 piksellik bir kare hareket eder (yakalamanın küçük değişimleri görmesi)\n");
        return 0;
    }
    const double fps = args.getDouble("fps", 30.0);
    const double jitter = args.getDouble("jitter", 0.0);
    const int flashEvery = args.getInt("flash", 0);
    const bool flashPatch = args.has("flash-patch");
    std::FILE* flashLog = nullptr;
    if (flashEvery > 0) {
        flashLog = std::fopen(args.get("flash-log", "fg_flash.txt").c_str(), "w");
        if (!flashLog) {
            std::fprintf(stderr, "HATA: flaş günlüğü açılamadı\n");
            return 1;
        }
    }
    const double seconds = args.getDouble("seconds", 0.0);
    const bool tiny = args.has("tiny");
    ImageRGBA8 tiny0;
    SceneType scene = SceneType::Objects;
    if (args.has("scene")) parseScene(args.get("scene"), scene);
    const auto res = tools::parseResList(args.get("res"), {{1280, 720}}).front();

    timeBeginPeriod(1);
    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = wndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"GarlyFGTestWindow";
    RegisterClassExW(&wc);
    RECT r{0, 0, res.w, res.h};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"GarlyFG Test Penceresi", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                                CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr);
    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);

    ThreadPool pool;
    // Live tests need the frame rate: aliased by default (--aa N for anti-aliased content).
    SyntheticScene::setDefaultAntiAlias(args.getInt("aa", 1));
    SyntheticScene sc(scene, res.w, res.h, 11);
    ImageRGBA8 img;
    std::vector<uint8_t> bgra(static_cast<size_t>(res.w) * res.h * 4);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = res.w;
    bmi.bmiHeader.biHeight = -res.h;  // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    std::printf("fg_testwindow: %dx%d, %s, %.1f FPS (jitter %.0f%%) - Esc ile kapat\n", res.w, res.h, toString(scene),
                fps, jitter * 100);
    std::mt19937 rng(5);
    std::normal_distribution<double> gauss(0.0, 1.0);
    const double start = nowSeconds();
    double next = start;
    long long frame = 0;
    MSG msg;
    while (!g_quit) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) g_quit = true;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (g_quit) break;
        if (seconds > 0 && nowSeconds() - start > seconds) break;

        const bool flash = flashEvery > 0 && frame > 0 && frame % flashEvery == 0;
        // --tiny: static picture, only a 6x6 px square moves (tests that capture notices small changes).
        if (!tiny || frame == 0) sc.render(tiny ? 0.0 : static_cast<double>(frame), img, &pool);
        if (tiny) {
            static int px = -1, py = -1;
            auto square = [&](int x0, int y0, bool on) {
                for (int y = y0; y < y0 + 6 && y < img.height; ++y)
                    for (int x = x0; x < x0 + 6 && x < img.width; ++x) {
                        uint8_t* d = img.at(x, y);
                        d[0] = d[1] = d[2] = on ? 255 : static_cast<uint8_t>(d[0] ^ 0);
                    }
            };
            if (px >= 0) { sc.render(0.0, tiny0, &pool); for (int y = py; y < py + 6; ++y) std::memcpy(img.at(px, y), tiny0.at(px, y), 24); }
            px = 100 + static_cast<int>(frame % 600);
            py = img.height / 3;
            square(px, py, true);
        }
        if (flash && !flashPatch) std::fill(img.pixels.begin(), img.pixels.end(), static_cast<uint8_t>(255));
        if (flash && flashPatch) {
            const int x0 = img.width / 2 - 32, y0 = img.height / 2 - 32;
            for (int y = std::max(0, y0); y < std::min(img.height, y0 + 64); ++y)
                std::memset(img.at(std::max(0, x0), y), 255, static_cast<size_t>(std::min(64, img.width - std::max(0, x0))) * 4);
        }
        for (size_t i = 0; i < bgra.size(); i += 4) {
            bgra[i] = img.pixels[i + 2];
            bgra[i + 1] = img.pixels[i + 1];
            bgra[i + 2] = img.pixels[i];
            bgra[i + 3] = 255;
        }
        RECT cr;
        GetClientRect(hwnd, &cr);
        HDC dc = GetDC(hwnd);
        const double presentTime = nowSeconds();
        StretchDIBits(dc, 0, 0, cr.right, cr.bottom, 0, 0, res.w, res.h, bgra.data(), &bmi, DIB_RGB_COLORS, SRCCOPY);
        ReleaseDC(hwnd, dc);
        if (flash && flashLog) {
            std::fprintf(flashLog, "%.7f\n", presentTime);
            std::fflush(flashLog);
        }
        ++frame;

        double dt = 1.0 / fps;
        if (jitter > 0) dt *= std::max(0.3, 1.0 + jitter * std::clamp(gauss(rng), -2.5, 2.5));
        next += dt;
        if (nowSeconds() - next > 0.25) next = nowSeconds();  // fell behind: resync
        waitUntil(next);
    }
    const double elapsed = nowSeconds() - start;
    std::printf("fg_testwindow: %lld kare, %.1f sn, ort. %.1f FPS\n", frame, elapsed, frame / std::max(elapsed, 1e-3));
    if (flashLog) std::fclose(flashLog);
    timeEndPeriod(1);
    return 0;
}

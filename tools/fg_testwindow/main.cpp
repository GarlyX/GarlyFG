// fg_testwindow - a stand-in "game": a window that plays a synthetic scene at a fixed
// (optionally jittery) frame rate. Use it to test live mode without a real game:
//
//   fg_testwindow [--fps 30] [--scene game3d|objects|pan|rotate|fast|scenecut|veryfast|hudalpha|fade] [--res 1280x720]
//                 [--jitter 0.0] [--seconds 0] [--flash N --flash-log FILE] [--interactive]
//   --scene game3d (default): a 3D courtyard seen by a first-person camera that walks, runs, strafes and flicks the
//              view like a mouse (30 s loop); the world runs in real time, so a slow or jittery frame rate shows
//              the motion a game would. --interactive: walk yourself (WASD, Shift runs, mouse looks, Esc quits).
//   Presentation: a D3D11 flip-model swap chain like a game; game3d is rendered on the GPU (d3d11/game3d_gpu, the
//   same scene as the CPU reference; --cpu-render: CPU ray caster, ~6 FPS at 720p). --gpu-load 0.9: GPU work per
//   frame (rendering + an extra load) as a share of the frame interval: a game keeps the GPU busy, which delays
//   GarlyFG's GPU work and presents. --gdi: old GDI path (CPU rendering).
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
#if defined(GARLYFG_TESTWINDOW_GPU)
#include "game3d.hpp"
#include "gpu_present.hpp"
#endif

using namespace gfg;

namespace {

bool g_quit = false;
bool g_hideCursor = false;
bool g_resized = false;           // WM_SIZE: the GPU renderer follows the client size
bool g_toggleFullscreen = false;  // F11 / Alt+Enter
bool g_fullscreen = false;
WINDOWPLACEMENT g_windowed{sizeof(WINDOWPLACEMENT)};

// Borderless fullscreen like a game's "fullscreen window" mode: a popup covering the monitor.
void setFullscreen(HWND h, bool on) {
    if (on == g_fullscreen) return;
    g_fullscreen = on;
    if (on) {
        GetWindowPlacement(h, &g_windowed);
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
        SetWindowLongW(h, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(h, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                     mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
    } else {
        SetWindowLongW(h, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
        SetWindowPlacement(h, &g_windowed);
        SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
    }
}
long g_mouseDx = 0, g_mouseDy = 0;  // raw mouse movement since the last frame (interactive mode)

LRESULT CALLBACK wndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_INPUT: {
            RAWINPUT ri{};
            UINT size = sizeof(ri);
            if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, &ri, &size, sizeof(RAWINPUTHEADER)) != static_cast<UINT>(-1) &&
                ri.header.dwType == RIM_TYPEMOUSE && !(ri.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE)) {
                g_mouseDx += ri.data.mouse.lLastX;
                g_mouseDy += ri.data.mouse.lLastY;
            }
            return DefWindowProcW(h, msg, wp, lp);
        }
        case WM_SETCURSOR:
            if (g_hideCursor && LOWORD(lp) == HTCLIENT) {
                SetCursor(nullptr);
                return TRUE;
            }
            return DefWindowProcW(h, msg, wp, lp);
        case WM_CLOSE: g_quit = true; DestroyWindow(h); return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
        case WM_SIZE: g_resized = true; return 0;
        case WM_SYSKEYDOWN:
            if (wp == VK_RETURN && (lp & (1 << 29))) {  // Alt+Enter
                g_toggleFullscreen = true;
                return 0;
            }
            return DefWindowProcW(h, msg, wp, lp);
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) { g_quit = true; DestroyWindow(h); }
            if (wp == VK_F11) g_toggleFullscreen = true;
            return 0;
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
        std::printf("fg_testwindow [--fps 30] [--scene game3d|objects|pan|rotate|fast|scenecut|veryfast|hudalpha|fade] [--res 1280x720]\n"
                    "              [--jitter 0.0] [--seconds 0] [--flash N --flash-log FILE [--flash-patch]] [--tiny] [--interactive]\n"
                    "  --scene game3d (varsayılan): 3B avlu, yürüyen / koşan / fareyle hızla dönen birinci şahıs kamera\n"
                    "  --interactive: game3d'de kendiniz gezin (WASD, Shift koşar, fare bakar, Esc çıkar)\n"
                    "  --gpu-load 0.9: her karede kare süresinin bu payı kadar GPU işi (çizim + ek yük; oyun gibi GPU'yu doldurur)\n"
                    "  --cpu-render: game3d'yi GPU yerine CPU'da çiz (referans, yavaş)\n"
                    "  --fullscreen: kenarlıksız tam ekran (F11 / Alt+Enter geçiş); pencere boyutlanabilir\n"
                    "  --vsync: dikey eşitlemeyle sun; --render-scale 1.0: çizim çözünürlüğü / pencere (0.25-2)\n"
                    "  --gdi: D3D11 takas zinciri yerine eski GDI çizimi\n"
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
    SceneType scene = SceneType::Game3D;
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
    sc.setFrameRate(fps);
    const bool game = scene == SceneType::Game3D;
    const bool interactive = game && args.has("interactive");
    SyntheticScene::CameraPose pose = sc.scriptedCamera(0.0);
    if (interactive) {
        RAWINPUTDEVICE rid{0x01, 0x02, 0, hwnd};  // generic desktop mouse
        RegisterRawInputDevices(&rid, 1, sizeof(rid));
        std::printf("Etkileşimli: WASD yürü, Shift koş, fare ile bak, Esc çık\n");
    }
    double lastMove = nowSeconds();
#if defined(GARLYFG_TESTWINDOW_GPU)
    GpuPresenter gpu;
    bool useGpu = !args.has("gdi");
    const double gpuLoad = std::clamp(args.getDouble("gpu-load", 0.9), 0.0, 3.0);
    if (useGpu) {
        std::string gerr;
        if (!gpu.start(hwnd, res.w, res.h, fps, gpuLoad, &gerr)) {
            std::fprintf(stderr, "UYARI: %s - GDI ile devam\n", gerr.c_str());
            useGpu = false;
        } else {
            std::printf("Sunum: D3D11 takas zinciri (flip), GPU yükü kare süresinin %%%.0f'i (%.1f ms)\n", gpuLoad * 100,
                        gpu.targetMs());
        }
    }
    bool reportedLoad = false;
    Game3D world(11);  // same seed as the CPU scene below
    bool gpuGame = false;
    if (useGpu && game && !tiny && !args.has("cpu-render")) {
        std::string gerr;
        gpuGame = gpu.startGame(world, &gerr);
        if (!gpuGame) std::fprintf(stderr, "UYARI: GPU çizici: %s - CPU ile çizilir\n", gerr.c_str());
        else std::printf("Çizim: GPU (game3d)\n");
    }
#endif
    ImageRGBA8 img;
    std::vector<uint8_t> bgra(static_cast<size_t>(res.w) * res.h * 4);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = res.w;
    bmi.bmiHeader.biHeight = -res.h;  // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    const double renderScale = std::clamp(args.getDouble("render-scale", 1.0), 0.25, 2.0);
#if defined(GARLYFG_TESTWINDOW_GPU)
    if (useGpu) gpu.setVsync(args.has("vsync"));
#endif
    if (args.has("fullscreen")) setFullscreen(hwnd, true);
    g_resized = true;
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
        if (g_toggleFullscreen) {
            g_toggleFullscreen = false;
            setFullscreen(hwnd, !g_fullscreen);
            std::printf("%s\n", g_fullscreen ? "Tam ekran (kenarlıksız)" : "Pencere");
            std::fflush(stdout);
        }
#if defined(GARLYFG_TESTWINDOW_GPU)
        if (g_resized && gpuGame) {
            g_resized = false;
            RECT cr;
            GetClientRect(hwnd, &cr);
            if (cr.right > 0 && cr.bottom > 0) {
                const int rw = std::max(64, static_cast<int>(cr.right * renderScale + 0.5));
                const int rh = std::max(64, static_cast<int>(cr.bottom * renderScale + 0.5));
                if (rw != gpu.width() || rh != gpu.height()) {
                    std::string rerr;
                    if (!gpu.resize(rw, rh, &rerr)) std::fprintf(stderr, "UYARI: %s\n", rerr.c_str());
                    else std::printf("Çizim çözünürlüğü: %dx%d\n", rw, rh);
                    std::fflush(stdout);
                }
            }
        }
        if (gpuGame && IsIconic(hwnd)) {  // minimised: a game keeps running without presenting
            next += 1.0 / fps;
            if (nowSeconds() - next > 0.25) next = nowSeconds();
            waitUntil(next);
            continue;
        }
#endif

        const bool flash = flashEvery > 0 && frame > 0 && frame % flashEvery == 0;
        // --tiny: static picture, only a 6x6 px square moves (tests that capture notices small changes).
        // game3d: the world runs in real time (a late or jittery frame shows the later moment, like a game).
        const double sceneTime = game ? (nowSeconds() - start) * fps : static_cast<double>(frame);
        if (interactive) {
            const double now = nowSeconds();
            const float dt = static_cast<float>(std::min(0.1, now - lastMove));
            lastMove = now;
            const bool focused = GetForegroundWindow() == hwnd;
            g_hideCursor = focused;
            if (focused) {
                RECT cr;
                GetClientRect(hwnd, &cr);
                MapWindowPoints(hwnd, nullptr, reinterpret_cast<POINT*>(&cr), 2);
                ClipCursor(&cr);
                pose.yaw += 0.0025f * static_cast<float>(g_mouseDx);
                pose.pitch = std::clamp(pose.pitch - 0.0025f * static_cast<float>(g_mouseDy), -1.3f, 1.3f);
                const float speed = (GetAsyncKeyState(VK_SHIFT) & 0x8000) ? 8.0f : 4.0f;
                float fx = 0, fz = 0;
                if (GetAsyncKeyState('W') & 0x8000) fz += 1;
                if (GetAsyncKeyState('S') & 0x8000) fz -= 1;
                if (GetAsyncKeyState('D') & 0x8000) fx += 1;
                if (GetAsyncKeyState('A') & 0x8000) fx -= 1;
                const float sy = std::sin(pose.yaw), cy = std::cos(pose.yaw);
                pose.x = std::clamp(pose.x + (fz * sy + fx * cy) * speed * dt, -23.0f, 21.0f);
                pose.z = std::clamp(pose.z + (fz * cy - fx * sy) * speed * dt, -29.0f, 23.0f);
            } else {
                ClipCursor(nullptr);
            }
            g_mouseDx = g_mouseDy = 0;
            sc.setCamera(&pose);
        }
#if defined(GARLYFG_TESTWINDOW_GPU)
        if (gpuGame) {
            Game3DGpu::View view;
            view.seconds = 3.7 + sceneTime / fps;  // SyntheticScene's game3d time
            view.cam = world.scriptedCamera(view.seconds);
            if (interactive) {
                view.cam.pos = Vec3{pose.x, pose.y, pose.z};
                view.cam.yaw = pose.yaw;
                view.cam.pitch = pose.pitch;
            }
            view.aa = sc.antiAlias();
            view.flash = flash ? (flashPatch ? 2 : 1) : 0;
            view.frame = static_cast<uint32_t>(frame);
            const double presentTime = nowSeconds();
            gpu.presentGame(view);
            if (!reportedLoad && gpu.calibrated()) {
                std::printf("GPU yükü ayarlandı: kare başına %.1f ms çizim + %.1f ms ek iş (hedef %.1f ms)\n",
                            gpu.renderMs(), gpu.loadMs(), gpu.targetMs());
                std::fflush(stdout);
                reportedLoad = true;
            }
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
            continue;
        }
#endif
        if (!tiny || frame == 0) sc.render(tiny ? 0.0 : sceneTime, img, &pool);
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
        double presentTime = 0.0;
#if defined(GARLYFG_TESTWINDOW_GPU)
        if (useGpu) {
            presentTime = nowSeconds();
            gpu.present(img.pixels.data(), img.width * 4);
            if (!reportedLoad && gpu.calibrated() && gpu.targetMs() > 0.0) {
                std::printf("GPU yükü ayarlandı: kare başına %.1f ms GPU işi\n", gpu.loadMs());
                std::fflush(stdout);
                reportedLoad = true;
            }
        } else
#endif
        {
            for (size_t i = 0; i < bgra.size(); i += 4) {
                bgra[i] = img.pixels[i + 2];
                bgra[i + 1] = img.pixels[i + 1];
                bgra[i + 2] = img.pixels[i];
                bgra[i + 3] = 255;
            }
            RECT cr;
            GetClientRect(hwnd, &cr);
            HDC dc = GetDC(hwnd);
            presentTime = nowSeconds();
            StretchDIBits(dc, 0, 0, cr.right, cr.bottom, 0, 0, res.w, res.h, bgra.data(), &bmi, DIB_RGB_COLORS, SRCCOPY);
            ReleaseDC(hwnd, dc);
        }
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
    if (interactive) ClipCursor(nullptr);
    const double elapsed = nowSeconds() - start;
    std::printf("fg_testwindow: %lld kare, %.1f sn, ort. %.1f FPS\n", frame, elapsed, frame / std::max(elapsed, 1e-3));
    if (flashLog) std::fclose(flashLog);
    timeEndPeriod(1);
    return 0;
}

// fg_testwindow - the test game: a window that plays a synthetic scene at a fixed (optionally jittery) frame rate,
// so live mode can be tested without a real game:
//
//   fg_testwindow [--fps 30] [--scene game3d|objects|pan|rotate|fast|scenecut|veryfast|hudalpha|fade] [--res 1280x720]
//                 [--jitter 0.0] [--seconds 0] [--flash N --flash-log FILE] [--interactive] [--fullscreen]
//   --scene game3d (default): a 3D courtyard seen by a first-person camera that walks, runs, strafes and flicks the
//              view like a mouse; the world runs in real time, so a slow or jittery frame rate shows the motion a
//              game would. --interactive (or C in the window): walk yourself (WASD, Shift runs, mouse looks).
//   Presentation: a D3D11 flip-model swap chain like a game; game3d is rendered on the GPU (d3d11/game3d_gpu, the
//   same scene as the CPU reference; --cpu-render: CPU ray caster, ~6 FPS at 720p). --gpu-load 0.9: GPU work per
//   frame (rendering + an extra load) as a share of the frame interval: a game keeps the GPU busy, which delays
//   GarlyFG's GPU work and presents. --gdi: old GDI path (CPU rendering).
//   Keys (game3d on the GPU): F1 info panel, 1-8 frame rate cap, G GPU load, V V-Sync, P pause, C free camera,
//   F11 / Alt+Enter borderless fullscreen, F12 screenshot (BMP), T frame pacing profile, Esc quits. Every change is
//   printed to the console.
//   --pacing steady|jitter|hitch|varying|drops: how frames are paced like a game: even, jittery (20 %), hitches
//   (a 60-250 ms stall every 3-7 s, like shader compilation or streaming), varying (the frame rate follows the
//   scene's load between 62 % and 100 % of the cap over 9 s) or single dropped frames (5 % of frames take twice as
//   long). The world runs in real time, so a late frame shows a larger step.
//   Camera route (game3d on the GPU): 62 s, the classic 30 s route of the CPU reference followed by a sprint, aiming
//   down sights (zoom), jumps, crouching, a 360 degree pan, a circle strafe, a run along the fence and the way back
//   (--route classic: only the first 30 s). Every part is named (info panel, console); [ and ] jump to the previous /
//   next part, L loops the current one, --segment ID starts looping that part (--list-segments).
//   --hud full|minimal|classic|off (H cycles): a game HUD (minimap rotating with the view, compass, health,
//   stamina, ammo changing during bursts, objective distance, subtitles with an outline, hit markers, damage
//   vignette), only crosshair + subtitles, the CPU reference's pixel HUD, or none.
//   --night (N): a moonlit night with stars, three street lamps (one broken, flickering), lit windows (one
//   flickering like a television) and a flashlight (F) that follows the view a little late and casts shadows.
//   --post off|film|full (B cycles): game post-processing over the scene, under the HUD: film = film grain that
//   changes every frame, vignette and chromatic aberration; full = film + camera motion blur (4 sample times per
//   pixel across a 180 degree shutter).
//   --preset clean|shooter|explore|night|stress: option sets (explicit options override them).
//   --record DIR [--record-fps 120] [--record-frames 240]: renders the test game with a fixed time step into a
//   corpus (frame_00000.bmp ..., times.txt) without the info panel; fg_quality --corpus DIR --stride 2 then
//   measures interpolation against the exact in-between frames (120 Hz recording, stride 2 = a 60 FPS game).
//   --camera X,Z,YAW[,PITCH] (metres, degrees): a fixed free camera; --world-time T: start the world at T seconds
//   (walkers, explosions, HUD timeline) - reproducible views for screenshots and recordings.
//   --effects on|off (E): a burning barrel with smoke, sparks and a flickering light, an explosion every 11 s,
//   puddles with rippled reflections, window glass reflecting the sky, specular metal, muzzle flashes.
//   --shot FILE --shot-at 2.0: save the frame shown 2 s after the start (checks without a screen capture).
//   --flash N: every N-th frame is pure white; its present time (QPC seconds) is appended to FILE.
//              fg_latency matches these with what appears on screen (end-to-end latency).
//   --flash-patch: only a 64x64 white square in the centre flashes (the frame is not a scene cut, so
//              GarlyFG keeps interpolating / extrapolating and the latency of each mode is measured).
//   garlyfg --capture "GarlyFG Test" -m 2

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <windows.h>
#include <timeapi.h>

#include <chrono>
#include <deque>
#include <filesystem>
#include <future>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "garlyfg/image_io.hpp"
#include "tool_common.hpp"
#if defined(GARLYFG_TESTWINDOW_GPU)
#include "game3d.hpp"
#include "game_hud.hpp"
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
long g_mouseDx = 0, g_mouseDy = 0;  // raw mouse movement since the last frame (free camera)
std::vector<UINT> g_keys;           // key presses for the main loop (no auto-repeat)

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
            if (wp == VK_F10) return 0;
            return DefWindowProcW(h, msg, wp, lp);
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) { g_quit = true; DestroyWindow(h); }
            else if (wp == VK_F11) g_toggleFullscreen = true;
            else if (!(lp & (1 << 30))) g_keys.push_back(static_cast<UINT>(wp));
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

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::string fmt(const char* f, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, f);
    std::vsnprintf(buf, sizeof(buf), f, ap);
    va_end(ap);
    return buf;
}

void say(const std::string& s) {
    std::printf("%s\n", s.c_str());
    std::fflush(stdout);
}

constexpr double kFpsCaps[] = {30, 40, 45, 60, 90, 120, 144, 0};  // keys 1-8 (0 = unlimited)

enum class Pacing { Steady, Jitter, Hitch, Varying, Drops, Count };
const char* const kPacingIds[] = {"steady", "jitter", "hitch", "varying", "drops"};
const char* const kPacingNames[] = {"sabit", "titreşimli (%20)", "takılmalı (3-7 sn'de bir)",
                                    "değişken (sınırın %62-100'ü)", "kare düşmeli (%5)"};

}  // namespace

int main(int argc, char** argv) {
    tools::initConsole();
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    // --preset: its options go first, so options given explicitly override them.
    std::vector<std::string> argList;
    {
        const tools::Args raw(argc, argv);
        const std::string preset = raw.get("preset");
        if (preset == "clean") argList = {"--hud", "off", "--effects", "off", "--post", "off"};
        else if (preset == "shooter") argList = {"--fps", "60", "--hud", "full", "--effects", "on", "--post", "off", "--pacing", "steady"};
        else if (preset == "explore") argList = {"--fps", "40", "--hud", "full", "--effects", "on", "--post", "film", "--pacing", "varying"};
        else if (preset == "night") argList = {"--fps", "30", "--night", "--hud", "full", "--effects", "on", "--post", "film"};
        else if (preset == "stress") argList = {"--fps", "45", "--hud", "full", "--effects", "on", "--post", "full", "--pacing", "hitch", "--gpu-load", "0.95"};
        else if (!preset.empty()) std::fprintf(stderr, "UYARI: bilinmeyen hazır ayar %s (clean, shooter, explore, night, stress)\n", preset.c_str());
        for (int i = 1; i < argc; ++i) argList.push_back(argv[i]);
    }
    std::vector<char*> argPtrs{argv[0]};
    for (std::string& a : argList) argPtrs.push_back(a.data());
    tools::Args args(static_cast<int>(argPtrs.size()), argPtrs.data());
    if (args.has("help") || args.has("h")) {
        std::printf("fg_testwindow [--fps 30] [--scene game3d|objects|pan|rotate|fast|scenecut|veryfast|hudalpha|fade] [--res 1280x720]\n"
                    "              [--jitter 0.0] [--seconds 0] [--flash N --flash-log FILE [--flash-patch]] [--tiny] [--interactive]\n"
                    "  --scene game3d (varsayılan): 3B avlu, yürüyen / koşan / fareyle hızla dönen birinci şahıs kamera\n"
                    "  --interactive: game3d'de kendiniz gezin (WASD, Shift koşar, fare bakar; pencerede C ile de)\n"
                    "  --gpu-load 0.9: her karede kare süresinin bu payı kadar GPU işi (çizim + ek yük; oyun gibi GPU'yu doldurur)\n"
                    "  --cpu-render: game3d'yi GPU yerine CPU'da çiz (referans, yavaş)\n"
                    "  --fullscreen: kenarlıksız tam ekran (F11 / Alt+Enter geçiş); pencere boyutlanabilir\n"
                    "  --vsync: dikey eşitlemeyle sun; --render-scale 1.0: çizim çözünürlüğü / pencere (0.25-2)\n"
                    "  --no-info: bilgi paneli kapalı başlar (F1)\n"
                    "  --hud full|minimal|classic|off: oyun HUD'u (mini harita, pusula, can, mermi, altyazı), sade,\n"
                    "             CPU referansının HUD'u ya da yok; pencerede H ile değişir\n"
                    "  --effects on|off: duman, kıvılcım, ateş ışığı, patlama, su birikintisi yansımaları, cam yansıması,\n"
                    "             namlu ışığı (varsayılan açık); pencerede E ile değişir\n"
                    "  --night: gece (ay, yıldızlar, sokak lambaları, yanan pencereler, el feneri); pencerede N gece, F fener\n"
                    "  --post off|film|full: son işlem: film (film greni, vinyet, renk sapması), full (+ hareket bulanıklığı);\n"
                    "             pencerede B ile değişir\n"
                    "  --preset clean|shooter|explore|night|stress: hazır ayarlar (temiz sahne; 60 FPS nişancı; 40 FPS keşif,\n"
                    "             değişken FPS, film; 30 FPS gece + fener; 45 FPS takılmalı, bulanıklık, ağır GPU)\n"
                    "  --record KLASÖR [--record-fps 120] [--record-frames 240]: sabit adımlı korpus kaydı (fg_quality --corpus)\n"
                    "  --camera X,Z,YAW[,PITCH]: sabit serbest kamera (metre, derece); --world-time T: dünya saati T sn'den başlar\n"
                    "  --route classic: yalnız klasik 30 sn'lik rota (varsayılan: 62 sn, zoom / zıplama / çömelme / daire ile)\n"
                    "  --segment ID: bu bölümü döngüyle oynat (--list-segments: bölümler); pencerede [ ] bölüm, L döngü\n"
                    "  --pacing steady|jitter|hitch|varying|drops: kare zamanlaması (sabit, titreşimli, takılmalı,\n"
                    "             değişken FPS, tek kare düşmeleri); pencerede T ile değişir\n"
                    "  --shot DOSYA [--shot-at 2.0]: başlangıçtan bu kadar sonraki kareyi BMP olarak kaydet (F12 de kaydeder)\n"
                    "  --gdi: D3D11 takas zinciri yerine eski GDI çizimi\n"
                    "  --flash-patch: tüm kare yerine ortada 64x64 beyaz kare (sahne kesmesi sayılmaz, modların gecikmesi ölçülür)\n"
                    "  --tiny: sabit resim, yalnız 6x6 piksellik bir kare hareket eder (yakalamanın küçük değişimleri görmesi)\n"
                    "Tuşlar: F1 panel, 1-8 FPS sınırı (30/40/45/60/90/120/144/sınırsız), G GPU yükü, V V-Sync, P duraklat,\n"
                    "        C serbest kamera, T kare zamanlaması, [ ] bölüm, L bölüm döngüsü, H HUD, E efektler, N gece, F fener, B son işlem,\n"
                    "        F11 / Alt+Enter tam ekran, F12 ekran görüntüsü, Esc çık\n");
        return 0;
    }
    const bool extendedRoute = args.get("route") != "classic";
    const auto& segments = Game3D::segments(extendedRoute);
    const double routeLen = Game3D::routeLength(extendedRoute);
    if (args.has("list-segments")) {
        for (const auto& sg : segments) std::printf("  %-10s %5.1f-%5.1f sn  %s\n", sg.id, sg.t0, sg.t1, sg.name);
        return 0;
    }
    double fps = args.getDouble("fps", 30.0);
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
    const double sceneRate = fps > 0 ? fps : 60.0;  // CPU scenes: scene time in frames at this rate
    sc.setFrameRate(sceneRate);
    const bool game = scene == SceneType::Game3D;
    bool freeCam = game && args.has("interactive");
    SyntheticScene::CameraPose pose = sc.scriptedCamera(3.7);
    if (game) {
        RAWINPUTDEVICE rid{0x01, 0x02, 0, hwnd};  // generic desktop mouse (free camera)
        RegisterRawInputDevices(&rid, 1, sizeof(rid));
    }
    if (freeCam) std::printf("Serbest kamera: WASD yürü, Shift koş, fare ile bak, C senaryoya döner, Esc çık\n");
    double loadShare = std::clamp(args.getDouble("gpu-load", 0.9), 0.0, 3.0);
    bool vsync = args.has("vsync");
#if defined(GARLYFG_TESTWINDOW_GPU)
    GpuPresenter gpu;
    bool useGpu = !args.has("gdi");
    if (useGpu) {
        std::string gerr;
        if (!gpu.start(hwnd, res.w, res.h, sceneRate, loadShare, &gerr)) {
            std::fprintf(stderr, "UYARI: %s - GDI ile devam\n", gerr.c_str());
            useGpu = false;
        } else {
            std::printf("Sunum: D3D11 takas zinciri (flip), GPU yükü kare süresinin %%%.0f'i (%.1f ms)\n", loadShare * 100,
                        gpu.targetMs());
        }
    }
    bool reportedLoad = false;
    Game3D world(11);  // same seed as the CPU scene
    bool gpuGame = false;
    if (useGpu && game && !tiny && !args.has("cpu-render")) {
        // The scene shaders compile on a worker thread while the window shows a loading screen like a game: the
        // window presents from the start (a capture started meanwhile keeps receiving frames) and stays responsive.
        std::string gerr;
        const double t0 = nowSeconds();
        std::future<bool> init = std::async(std::launch::async, [&] { return gpu.startGame(world, &gerr); });
        UiCanvas load;
        load.resize(res.w, res.h);
        ImageRGBA8 loadImg(res.w, res.h);
        const float ls = static_cast<float>(res.h) / 720.0f;
        while (init.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) {
            MSG lm;
            while (PeekMessageW(&lm, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&lm);
                DispatchMessageW(&lm);
            }
            const double t = nowSeconds() - t0;
            load.clear(0, 0, res.w, res.h);
            load.fillRect(0, 0, res.w, res.h, 0x0E1116, 1.0f);
            load.text(res.w / 2, res.h / 2 - static_cast<int>(40 * ls), L"GarlyFG test oyunu", std::max(14, static_cast<int>(34 * ls)),
                      0xFFD27A, 1.0f, 0, true, UiCanvas::Center);
            load.text(res.w / 2, res.h / 2 + static_cast<int>(10 * ls), L"Gölgelendiriciler derleniyor...",
                      std::max(10, static_cast<int>(16 * ls)), 0xC0C0C0, 1.0f, 0, false, UiCanvas::Center);
            const int bw = static_cast<int>(320 * ls), bh = std::max(3, static_cast<int>(4 * ls));
            const int bx = res.w / 2 - bw / 2, by = res.h / 2 + static_cast<int>(44 * ls);
            load.fillRect(bx, by, bw, bh, 0x303640, 1.0f);
            const int seg = bw / 4, pos = static_cast<int>(std::fmod(t * 0.8, 1.0) * (bw + seg)) - seg;
            load.fillRect(bx + std::max(0, pos), by, std::min(seg + std::min(0, pos), bw - std::max(0, pos)), bh, 0xFFD27A, 1.0f);
            std::memcpy(loadImg.pixels.data(), load.pixels(), loadImg.pixels.size());
            gpu.present(loadImg.pixels.data(), res.w * 4);
            Sleep(16);
        }
        gpuGame = init.get();
        if (!gpuGame) std::fprintf(stderr, "UYARI: GPU çizici: %s - CPU ile çizilir\n", gerr.c_str());
        else std::printf("Çizim: GPU (game3d), gölgelendiriciler %.1f sn'de hazır\n", nowSeconds() - t0);
        gpu.setLoad(fps, loadShare);  // calibrate on the game's frames, not the loading screen's
    }
    if (useGpu) gpu.setVsync(vsync);
    UiCanvas ui;
    GameHud gameHud(world);
    HudMode hud = HudMode::Full;
    if (args.has("hud") && !parseHudMode(args.get("hud"), hud))
        std::fprintf(stderr, "UYARI: bilinmeyen HUD %s (full, minimal, classic, off)\n", args.get("hud").c_str());
    Vec3 lastCamPos{};
    bool effects = args.get("effects", "on") != "off";
    bool night = args.has("night"), flashlight = true;
    int post = args.get("post") == "film" ? 1 : args.get("post") == "full" ? 2 : 0;  // off, film, full
    const char* const postNames[] = {"kapalı", "film (gren, vinyet, renk sapması)", "film + hareket bulanıklığı"};
    Game3D::Camera lastViewCam;
    bool haveLastCam = false;
    Vec3 lightDir{0.0f, 0.0f, 1.0f};
#endif
    bool showInfo = !args.has("no-info");
    // Recording: a fixed time step, no pacing, no info panel (its numbers are about the live window).
    const std::string recordDir = args.get("record");
    const double recordFps = std::clamp(args.getDouble("record-fps", 120.0), 1.0, 1000.0);
    const int recordFrames = std::max(1, args.getInt("record-frames", 240));
    int recorded = 0;
    std::FILE* recordTimes = nullptr;
    if (!recordDir.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(recordDir, ec);
        recordTimes = std::fopen((recordDir + "/times.txt").c_str(), "w");
        if (!recordTimes) {
            std::fprintf(stderr, "HATA: kayıt klasörü yazılamıyor: %s\n", recordDir.c_str());
            return 1;
        }
        showInfo = false;
    }
    Pacing pacing = Pacing::Steady;
    for (int i = 0; i < static_cast<int>(Pacing::Count); ++i)
        if (args.get("pacing") == kPacingIds[i]) pacing = static_cast<Pacing>(i);
    double nextHitch = 0.0, lastHitchMs = 0.0;
    std::string shotPath = args.get("shot");
    const double shotAt = args.getDouble("shot-at", 2.0);
    int shotCount = 0;
    bool shotNow = false;
    bool paused = false;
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
    if (args.has("fullscreen")) setFullscreen(hwnd, true);
    g_resized = true;
    std::printf("fg_testwindow: %dx%d, %s, %.1f FPS (jitter %.0f%%) - Esc ile kapat\n", res.w, res.h, toString(scene),
                fps, jitter * 100);
    std::mt19937 rng(5);
    std::normal_distribution<double> gauss(0.0, 1.0);
    const double start = nowSeconds();
    double next = start;
    double lastLoop = start, lastPresent = 0.0;
    double worldSeconds = 3.7;  // game3d time: SyntheticScene starts its script 3.7 s in (the fast flick)
    double camSeconds = 3.7;    // route time in [0, routeLen): jumps between parts, loops one part
    if (args.has("world-time")) worldSeconds = args.getDouble("world-time", 3.7);
    if (args.has("camera") && game) {
        float cx = 0, cz = 0, yawDeg = 0, pitchDeg = 0;
        if (std::sscanf(args.get("camera").c_str(), "%f,%f,%f,%f", &cx, &cz, &yawDeg, &pitchDeg) >= 3) {
            pose = {cx, 1.65f, cz, yawDeg * 3.14159265f / 180.0f, pitchDeg * 3.14159265f / 180.0f};
            freeCam = true;
        }
    }
    int loopSegment = -1, shownSegment = -1;
    if (args.has("segment")) {
        for (size_t i = 0; i < segments.size(); ++i)
            if (args.get("segment") == segments[i].id) loopSegment = static_cast<int>(i);
        if (loopSegment < 0) std::fprintf(stderr, "UYARI: bilinmeyen bölüm %s (--list-segments)\n", args.get("segment").c_str());
        else camSeconds = std::max(0.0, segments[static_cast<size_t>(loopSegment)].t0 - 0.5);
    }
    auto segmentAt = [&](double t) {
        for (size_t i = 0; i < segments.size(); ++i)
            if (t >= segments[i].t0 && t < segments[i].t1) return static_cast<int>(i);
        return static_cast<int>(segments.size()) - 1;
    };
    long long frame = 0, sceneFrame = 0;
    std::deque<double> intervals;  // recent present intervals (seconds), for the info panel
    double infoUpdated = 0.0;
    bool infoDirty = true;
    MSG msg;
    while (!g_quit) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) g_quit = true;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (g_quit) break;
        const double now = nowSeconds();
        if (seconds > 0 && now - start > seconds) break;
        const double loopDt = recordTimes ? 1.0 / recordFps : std::min(0.25, now - lastLoop);
        lastLoop = now;
        if (!paused) {
            worldSeconds += loopDt;
            camSeconds += loopDt;
            if (loopSegment >= 0) {  // loop one part with 0.5 s before and 0.3 s after it
                const auto& sg = segments[static_cast<size_t>(loopSegment)];
                if (camSeconds > std::min(routeLen, sg.t1 + 0.3)) camSeconds = std::max(0.0, sg.t0 - 0.5);
            }
            camSeconds = std::fmod(camSeconds, routeLen);
        }
        if (g_toggleFullscreen) {
            g_toggleFullscreen = false;
            setFullscreen(hwnd, !g_fullscreen);
            say(g_fullscreen ? "Tam ekran (kenarlıksız)" : "Pencere");
            infoDirty = true;
        }

        // --- keys ---
        for (UINT k : g_keys) {
            if (k >= '1' && k <= '8') {
                fps = kFpsCaps[k - '1'];
                say(fps > 0 ? fmt("FPS sınırı: %.0f", fps) : std::string("FPS sınırı: yok"));
#if defined(GARLYFG_TESTWINDOW_GPU)
                if (useGpu) gpu.setLoad(fps, loadShare);
                reportedLoad = false;
#endif
            } else if (k == 'G') {
                loadShare = loadShare < 0.25 ? 0.5 : loadShare < 0.75 ? 0.9 : 0.0;
                say(fmt("GPU yükü: kare süresinin %%%.0f'i", loadShare * 100));
#if defined(GARLYFG_TESTWINDOW_GPU)
                if (useGpu) gpu.setLoad(fps, loadShare);
                reportedLoad = false;
#endif
            } else if (k == 'V') {
                vsync = !vsync;
#if defined(GARLYFG_TESTWINDOW_GPU)
                if (useGpu) gpu.setVsync(vsync);
#endif
                say(vsync ? "V-Sync: açık" : "V-Sync: kapalı");
            } else if (k == 'P') {
                paused = !paused;
                say(paused ? "Duraklatıldı (aynı kare tekrar sunulur)" : "Devam");
            } else if (k == 'C' && game) {
                freeCam = !freeCam;
                if (freeCam) {
#if defined(GARLYFG_TESTWINDOW_GPU)
                    const Game3D::Camera c = world.scriptedCamera(camSeconds, extendedRoute);
                    pose = {c.pos.x, c.pos.y, c.pos.z, c.yaw, c.pitch};
#else
                    pose = sc.scriptedCamera(worldSeconds);
#endif
                    say("Kamera: serbest (WASD, Shift koş, fare bak)");
                } else {
                    ClipCursor(nullptr);
                    g_hideCursor = false;
                    sc.setCamera(nullptr);
                    say("Kamera: senaryo");
                }
            } else if (k == 'T') {
                pacing = static_cast<Pacing>((static_cast<int>(pacing) + 1) % static_cast<int>(Pacing::Count));
                nextHitch = 0.0;
                say(std::string("Kare zamanlaması: ") + kPacingNames[static_cast<int>(pacing)]);
            } else if (k == VK_OEM_4 || k == VK_OEM_6) {  // [ ]: previous / next part of the route
                const int cur = segmentAt(camSeconds), cnt = static_cast<int>(segments.size());
                const int to = k == VK_OEM_6 ? (cur + 1) % cnt : (camSeconds - segments[static_cast<size_t>(cur)].t0 > 1.0 ? cur : (cur + cnt - 1) % cnt);
                camSeconds = segments[static_cast<size_t>(to)].t0;
                if (loopSegment >= 0) loopSegment = to;
            } else if (k == 'L') {
                loopSegment = loopSegment >= 0 ? -1 : segmentAt(camSeconds);
                say(loopSegment >= 0 ? std::string("Bölüm döngüsü: ") + segments[static_cast<size_t>(loopSegment)].name
                                     : std::string("Bölüm döngüsü: kapalı"));
#if defined(GARLYFG_TESTWINDOW_GPU)
            } else if (k == 'H') {
                hud = static_cast<HudMode>((static_cast<int>(hud) + 1) % static_cast<int>(HudMode::Count));
                say(std::string("HUD: ") + hudModeName(hud));
            } else if (k == 'E') {
                effects = !effects;
                say(effects ? "Efektler: açık" : "Efektler: kapalı");
            } else if (k == 'B') {
                post = (post + 1) % 3;
                say(std::string("Son işlem: ") + postNames[post]);
            } else if (k == 'N') {
                night = !night;
                say(night ? "Gece" : "Gündüz");
            } else if (k == 'F') {
                flashlight = !flashlight;
                say(flashlight ? "El feneri: açık" : "El feneri: kapalı");
#endif
            } else if (k == VK_F12) {
                shotNow = true;
            } else if (k == VK_F1) {
                showInfo = !showInfo;
                say(showInfo ? "Bilgi paneli: açık" : "Bilgi paneli: kapalı");
            }
            infoDirty = true;
        }
        g_keys.clear();

#if defined(GARLYFG_TESTWINDOW_GPU)
        if (g_resized && gpuGame) {
            g_resized = false;
            RECT cr;
            GetClientRect(hwnd, &cr);
            if (cr.right > 0 && cr.bottom > 0) {
                const int rw = std::max(64, static_cast<int>(cr.right * renderScale + 0.5));
                const int rh = std::max(64, static_cast<int>(cr.bottom * renderScale + 0.5));
                if (rw != gpu.width() || rh != gpu.height() || ui.width() != rw || ui.height() != rh) {
                    std::string rerr;
                    if (!gpu.resize(rw, rh, &rerr)) std::fprintf(stderr, "UYARI: %s\n", rerr.c_str());
                    else if (ui.width() > 1) say(fmt("Çizim çözünürlüğü: %dx%d", rw, rh));
                    ui.resize(gpu.width(), gpu.height());
                    gameHud.forget();
                    infoDirty = true;
                }
            }
        }
        if (gpuGame && IsIconic(hwnd)) {  // minimised: a game keeps running without presenting
            next += 1.0 / (fps > 0 ? fps : 60.0);
            if (nowSeconds() - next > 0.25) next = nowSeconds();
            waitUntil(next);
            continue;
        }
#endif

        // --- free camera ---
        if (freeCam) {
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
                const float dt = paused ? 0.0f : static_cast<float>(loopDt);
                pose.x = std::clamp(pose.x + (fz * sy + fx * cy) * speed * dt, -23.0f, 21.0f);
                pose.z = std::clamp(pose.z + (fz * cy - fx * sy) * speed * dt, -29.0f, 23.0f);
            } else {
                ClipCursor(nullptr);
            }
            sc.setCamera(&pose);
        }
        g_mouseDx = g_mouseDy = 0;

        const bool flash = flashEvery > 0 && frame > 0 && frame % flashEvery == 0;
        double presentTime = 0.0;
#if defined(GARLYFG_TESTWINDOW_GPU)
        if (gpuGame) {
            Game3DGpu::View view;
            view.seconds = worldSeconds;
            view.cam = world.scriptedCamera(camSeconds, extendedRoute);
            const int segment = segmentAt(camSeconds);
            if (!freeCam && segment != shownSegment) {
                shownSegment = segment;
                say(fmt("> %s", segments[static_cast<size_t>(segment)].name));
                infoDirty = true;
            }
            if (freeCam) {
                view.cam.pos = Vec3{pose.x, pose.y, pose.z};
                view.cam.yaw = pose.yaw;
                view.cam.pitch = pose.pitch;
            }
            view.aa = sc.antiAlias();
            view.flash = flash ? (flashPatch ? 2 : 1) : 0;
            view.frame = static_cast<uint32_t>(frame);
            view.classicHud = hud == HudMode::Classic;
            view.effects = effects;
            view.night = night;
            view.grain = view.vignette = view.chromatic = post >= 1;
            if (post == 2 && haveLastCam) {
                // No blur across a jump (route part change, loop): more than 2 m or 60 degrees in one frame.
                const float dx = view.cam.pos.x - lastViewCam.pos.x, dy = view.cam.pos.y - lastViewCam.pos.y,
                            dz = view.cam.pos.z - lastViewCam.pos.z;
                const float dyaw = std::fabs(std::remainder(view.cam.yaw - lastViewCam.yaw, 6.2831853f));
                if (dx * dx + dy * dy + dz * dz < 4.0f && dyaw < 1.05f) {
                    view.motionBlur = 0.5f;
                    view.prevCam = lastViewCam;
                }
            }
            lastViewCam = view.cam;
            haveLastCam = true;
            view.flashlight = flashlight;
            {
                // The flashlight follows the view with a short lag (70 ms), like a hand-held light.
                const Game3D::Camera& c = view.cam;
                const Vec3 fwd{std::sin(c.yaw) * std::cos(c.pitch), std::sin(c.pitch), std::cos(c.yaw) * std::cos(c.pitch)};
                const float k = 1.0f - std::exp(-static_cast<float>(loopDt) / 0.07f);
                lightDir = Vec3{lightDir.x + (fwd.x - lightDir.x) * k, lightDir.y + (fwd.y - lightDir.y) * k,
                                lightDir.z + (fwd.z - lightDir.z) * k};
                const float l = std::sqrt(lightDir.x * lightDir.x + lightDir.y * lightDir.y + lightDir.z * lightDir.z);
                if (l > 1e-4f) lightDir = Vec3{lightDir.x / l, lightDir.y / l, lightDir.z / l};
                view.lightDir = lightDir;
            }
            view.muzzle = hud == HudMode::Full ? muzzleFlash(worldSeconds) : 0.0f;
            {
                GameHud::State hs;
                hs.seconds = worldSeconds;
                hs.cam = view.cam;
                const float dx = view.cam.pos.x - lastCamPos.x, dz = view.cam.pos.z - lastCamPos.z;
                hs.speed = loopDt > 0 ? static_cast<float>(std::sqrt(dx * dx + dz * dz) / loopDt) : 0.0f;
                lastCamPos = view.cam.pos;
                hs.mode = hud;
                view.damage = gameHud.draw(ui, hs);
            }

            // --- info panel (top right): text 4 times a second, the frame time graph every frame ---
            const float s = static_cast<float>(ui.height()) / 720.0f;
            const int px = std::max(10, static_cast<int>(14 * s)), line = px + std::max(3, static_cast<int>(4 * s));
            const int smallPx = std::max(9, static_cast<int>(11 * s)), smallLine = smallPx + std::max(2, static_cast<int>(3 * s));
            const int pad = static_cast<int>(10 * s), pw = static_cast<int>(410 * s), gh = static_cast<int>(54 * s);
            const int x0 = ui.width() - pw - static_cast<int>(12 * s), y0 = static_cast<int>(12 * s);
            const int gx = x0 + pad, gw = pw - 2 * pad;
            static int panelH = 0, gy = 0;
            if (!showInfo) {
                if (panelH > 0) ui.clear(x0 - 4, y0 - 4, pw + 8, panelH + 8);
                panelH = 0;
            } else {
                if (infoDirty || now - infoUpdated > 0.25 || panelH == 0) {
                    infoDirty = false;
                    infoUpdated = now;
                    double sum = 0.0;
                    int n = 0;
                    for (auto it = intervals.rbegin(); it != intervals.rend() && sum < 0.5; ++it, ++n) sum += *it;
                    const double meas = n > 0 && sum > 0 ? n / sum : 0.0;
                    std::vector<std::pair<std::string, uint32_t>> lines;
                    lines.push_back({fmt("FPS %.1f  ·  kare %.1f ms  ·  sınır %s", meas, meas > 0 ? 1000.0 / meas : 0.0,
                                         fps > 0 ? fmt("%.0f", fps).c_str() : "yok"),
                                     0xFFFFFF});
                    lines.push_back({fmt("GPU %.1f ms / kare (çizim %.1f + ek %.1f)  ·  yük %%%.0f", gpu.totalMs(),
                                         gpu.renderMs(), gpu.loadMs(), loadShare * 100),
                                     0xFFFFFF});
                    lines.push_back({std::string("Zamanlama: ") + kPacingNames[static_cast<int>(pacing)] +
                                         (pacing == Pacing::Hitch && lastHitchMs > 0 ? fmt("  ·  son %.0f ms", lastHitchMs) : std::string()),
                                     pacing == Pacing::Steady ? 0xFFFFFFu : 0xFFE080u});
                    lines.push_back({fmt("%dx%d  ·  %s  ·  V-Sync %s", ui.width(), ui.height(),
                                         g_fullscreen ? "tam ekran" : "pencere", vsync ? "açık" : "kapalı"),
                                     0xFFFFFF});
                    if (!freeCam)
                        lines.push_back({fmt("Bölüm %d/%d: %s%s", segment + 1, static_cast<int>(segments.size()),
                                             segments[static_cast<size_t>(segment)].name, loopSegment >= 0 ? "  ·  döngü" : ""),
                                         0x9FD8FFu});
                    lines.push_back({std::string("HUD: ") + hudModeName(hud) + "  ·  efektler " + (effects ? "açık" : "kapalı") +
                                         (night ? std::string("  ·  gece") + (flashlight ? " + fener" : "") : std::string()),
                                     0xFFFFFFu});
                    lines.push_back({std::string("Son işlem: ") + postNames[post], 0xFFFFFFu});
                    lines.push_back({paused ? std::string("DURAKLATILDI (P)")
                                            : freeCam ? std::string("Kamera: serbest (WASD + fare, C)")
                                                      : std::string("Kamera: senaryo (C: serbest)"),
                                     paused ? 0xFF7070u : 0xFFFFFFu});
                    const int newH = 2 * pad + line * (1 + static_cast<int>(lines.size())) + static_cast<int>(10 * s) + gh +
                                     3 * smallLine;
                    ui.clear(x0 - 4, y0 - 4, pw + 8, std::max(panelH, newH) + 8);
                    panelH = newH;
                    ui.fillRect(x0, y0, pw, panelH, 0x000000, 0.58f);
                    int y = y0 + pad;
                    ui.text(x0 + pad, y, L"GarlyFG test oyunu", px, 0xFFD27A, 1.0f, 0, true);
                    for (const auto& l : lines) {
                        y += line;
                        ui.text(x0 + pad, y, widen(l.first), px, l.second);
                    }
                    gy = y + line + static_cast<int>(4 * s);
                    int fy = gy + gh + static_cast<int>(6 * s);
                    ui.text(x0 + pad, fy, L"F1 panel · 1-8 FPS · G GPU yükü · V V-Sync · P dur · T zamanlama", smallPx, 0xB0B0B0);
                    ui.text(x0 + pad, fy + smallLine, L"C kamera · [ ] bölüm · L döngü · H HUD · E efekt · N gece · F fener",
                            smallPx, 0xB0B0B0);
                    ui.text(x0 + pad, fy + 2 * smallLine, L"B son işlem · F11 tam ekran · F12 ekran görüntüsü · Esc çık",
                            smallPx, 0xB0B0B0);
                }
                // Frame time graph: one bar per presented frame (red above 1.25x the cap's interval), 0-50 ms.
                ui.clear(gx, gy, gw, gh);
                ui.fillRect(gx, gy, gw, gh, 0x000000, 0.58f);
                const double scaleMs = 50.0;
                const int bars = std::min<int>(static_cast<int>(intervals.size()), gw / 3);
                const double target = fps > 0 ? 1.0 / fps : 0.0;
                for (int i = 0; i < bars; ++i) {
                    const double v = intervals[intervals.size() - bars + i];
                    const int bh = std::clamp(static_cast<int>(v * 1000.0 / scaleMs * gh), 1, gh);
                    const bool slow = target > 0 && v > target * 1.25;
                    ui.fillRect(gx + gw - (bars - i) * 3, gy + gh - bh, 2, bh, slow ? 0xFF5050 : 0x60E070, 0.9f);
                }
                if (target > 0) {
                    const int ty = gy + gh - std::clamp(static_cast<int>(target * 1000.0 / scaleMs * gh), 1, gh);
                    ui.fillRect(gx, ty, gw, 1, 0xFFFFFF, 0.5f);
                }
            }
            gpu.uploadUi(ui);
            presentTime = nowSeconds();
            gpu.presentGame(view);
            if (recordTimes) {
                ImageRGBA8 rec(gpu.width(), gpu.height());
                std::vector<uint8_t> px8;
                char name[64];
                std::snprintf(name, sizeof(name), "/frame_%05d.bmp", recorded);
                std::string rerr;
                if (!gpu.readLastFrame(px8)) {
                    std::fprintf(stderr, "HATA: kare okunamadı\n");
                    break;
                }
                rec.pixels = std::move(px8);
                if (!saveBMP(recordDir + name, rec, &rerr)) {
                    std::fprintf(stderr, "HATA: %s\n", rerr.c_str());
                    break;
                }
                std::fprintf(recordTimes, "%.6f\n", recorded / recordFps);
                if (++recorded >= recordFrames) {
                    say(fmt("Kayıt: %d kare, %.0f Hz, %dx%d -> %s", recorded, recordFps, gpu.width(), gpu.height(),
                            recordDir.c_str()));
                    break;
                }
            }
            if (shotNow || (!shotPath.empty() && now - start >= shotAt)) {
                const std::string path = shotNow ? fmt("fg_testwindow_%03d.bmp", ++shotCount) : shotPath;
                shotNow = false;
                if (path == shotPath) shotPath.clear();
                ImageRGBA8 shot(gpu.width(), gpu.height());
                std::vector<uint8_t> px8;
                std::string serr;
                if (gpu.readLastFrame(px8)) {
                    shot.pixels = std::move(px8);
                    if (saveBMP(path, shot, &serr)) say("Ekran görüntüsü: " + path);
                    else std::fprintf(stderr, "UYARI: %s\n", serr.c_str());
                }
            }
            if (!reportedLoad && gpu.calibrated()) {
                say(fmt("GPU yükü ayarlandı: kare başına %.1f ms çizim + %.1f ms ek iş (hedef %.1f ms)", gpu.renderMs(),
                        gpu.loadMs(), gpu.targetMs()));
                reportedLoad = true;
            }
        } else
#endif
        {
            // --tiny: static picture, only a 6x6 px square moves (tests that capture notices small changes).
            // game3d: the world runs in real time (a late or jittery frame shows the later moment, like a game).
            const double sceneTime = game ? (worldSeconds - 3.7) * sceneRate : static_cast<double>(sceneFrame);
            if (!tiny || frame == 0) sc.render(tiny ? 0.0 : sceneTime, img, &pool);
            if (tiny) {
                static int tx = -1, ty = -1;
                auto square = [&](int x0, int y0) {
                    for (int y = y0; y < y0 + 6 && y < img.height; ++y)
                        for (int x = x0; x < x0 + 6 && x < img.width; ++x) {
                            uint8_t* d = img.at(x, y);
                            d[0] = d[1] = d[2] = 255;
                        }
                };
                if (tx >= 0) { sc.render(0.0, tiny0, &pool); for (int y = ty; y < ty + 6; ++y) std::memcpy(img.at(tx, y), tiny0.at(tx, y), 24); }
                tx = 100 + static_cast<int>(sceneFrame % 600);
                ty = img.height / 3;
                square(tx, ty);
            }
            if (flash && !flashPatch) std::fill(img.pixels.begin(), img.pixels.end(), static_cast<uint8_t>(255));
            if (flash && flashPatch) {
                const int x0 = img.width / 2 - 32, y0 = img.height / 2 - 32;
                for (int y = std::max(0, y0); y < std::min(img.height, y0 + 64); ++y)
                    std::memset(img.at(std::max(0, x0), y), 255, static_cast<size_t>(std::min(64, img.width - std::max(0, x0))) * 4);
            }
#if defined(GARLYFG_TESTWINDOW_GPU)
            if (useGpu) {
                presentTime = nowSeconds();
                gpu.present(img.pixels.data(), img.width * 4);
                if (!reportedLoad && gpu.calibrated() && gpu.targetMs() > 0.0) {
                    say(fmt("GPU yükü ayarlandı: kare başına %.1f ms GPU işi", gpu.totalMs()));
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
        }
        if (flash && flashLog) {
            std::fprintf(flashLog, "%.7f\n", presentTime);
            std::fflush(flashLog);
        }
        if (lastPresent > 0.0) {
            intervals.push_back(presentTime - lastPresent);
            if (intervals.size() > 600) intervals.pop_front();
        }
        lastPresent = presentTime;
        ++frame;
        if (!paused) ++sceneFrame;

        if (fps <= 0 || recordTimes) continue;  // unlimited / recording
        double dt = 1.0 / fps;
        std::uniform_real_distribution<double> uni(0.0, 1.0);
        switch (pacing) {
            case Pacing::Jitter: dt *= std::max(0.3, 1.0 + 0.2 * std::clamp(gauss(rng), -2.5, 2.5)); break;
            case Pacing::Hitch:
                if (nextHitch == 0.0) nextHitch = nowSeconds() + 3.0 + 4.0 * uni(rng);
                if (nowSeconds() >= nextHitch) {  // one long frame: shader compilation, streaming
                    lastHitchMs = 60.0 + 190.0 * uni(rng);
                    dt += lastHitchMs / 1000.0;
                    nextHitch = nowSeconds() + 3.0 + 4.0 * uni(rng);
                    infoDirty = true;
                }
                break;
            case Pacing::Varying: {  // heavier and lighter parts of the scene: 62-100 % of the cap over 9 s
                const double share = 0.81 + 0.19 * std::sin(2.0 * 3.14159265 * worldSeconds / 9.0);
                dt /= share * (1.0 + 0.03 * std::clamp(gauss(rng), -2.5, 2.5));
                break;
            }
            case Pacing::Drops:
                if (uni(rng) < 0.05) dt *= 2.0;  // a missed frame
                break;
            default: break;
        }
        if (jitter > 0) dt *= std::max(0.3, 1.0 + jitter * std::clamp(gauss(rng), -2.5, 2.5));
        next += dt;
        if (nowSeconds() - next > 0.25) next = nowSeconds();  // fell behind: resync
        waitUntil(next);
    }
    ClipCursor(nullptr);
    const double elapsed = nowSeconds() - start;
    std::printf("fg_testwindow: %lld kare, %.1f sn, ort. %.1f FPS\n", frame, elapsed, frame / std::max(elapsed, 1e-3));
    if (flashLog) std::fclose(flashLog);
    if (recordTimes) std::fclose(recordTimes);
    if (recordTimes && !gpuGame) std::fprintf(stderr, "UYARI: kayıt yalnız GPU çizimli game3d'de\n");
    timeEndPeriod(1);
    return 0;
}

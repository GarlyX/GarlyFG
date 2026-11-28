// GarlyFG - terminal UI application.
//
//   garlyfg                 interactive TUI (live demo, benchmark, quality test)
//   garlyfg --headless      run the pipeline without UI and print statistics
//   garlyfg --ui-test       render the UI for ~2 s off-screen and dump it as text
//   garlyfg --help

#include <filesystem>
#include <atomic>
#include <cstdio>
#include <deque>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "demo_runner.hpp"
#include "garlyfg/garlyfg.hpp"
#if defined(GARLYFG_HAS_LIVE)
#include "garlyfg/live.hpp"
#endif
#include "diagnostics.hpp"
#include "tui/canvas.hpp"
#include "tui/terminal.hpp"

#if defined(_WIN32)
#include <windows.h>
#endif

using namespace gfg;
using namespace gfg::tui;
using namespace gfg::app;

namespace {

std::string fmt(const char* f, double v) {
    char b[64];
    std::snprintf(b, sizeof(b), f, v);
    return b;
}

// Warning texts embed live numbers; compare only the leading words so a warning is reported once.
[[maybe_unused]] std::string warningKind(const std::string& w) { return w.substr(0, 16); }

std::string formatBytes(uint64_t b) {
    if (b >= (1ull << 30)) return fmt("%.1f GB", static_cast<double>(b) / (1ull << 30));
    return fmt("%.0f MB", static_cast<double>(b) / (1ull << 20));
}

struct CliOptions {
    bool help = false;
    bool diag = false;        // --diag: write a diagnostic report
    bool crashTest = false;   // --crash-test: crash on purpose (tests the minidump)
    bool headless = false;
    bool uiTest = false;
    int frames = 120;
    FGSettings settings;
    SceneType scene = SceneType::Objects;
    double fps = 30.0;
    int width = 1280, height = 720;
    // live mode
    std::string capture;     // window title / process substring
    bool listWindows = false;
    bool alwaysShow = false;
    bool noCounter = false;
    bool syncGpu = false;
    int vblankLock = -1;
    int hdr = -1;            // live: -1 follow the monitor, 0 SDR, 1 HDR
    int captureApi = 0;      // live: 0 auto, 1 WGC, 2 DXGI duplication
    double targetFps = 0.0;  // live: 0 = fixed multiplier, < 0 = display refresh, > 0 = rate
    bool anyArgs = false;
#if defined(GARLYFG_HAS_LIVE)
    LatencyMode latency = LatencyMode::Low;
#endif
    double seconds = 0.0;    // 0 = until Ctrl+C / window closed
};

bool parseCli(int argc, char** argv, CliOptions& o, std::string& err) {
    o.anyArgs = argc > 1;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) { err = a + " bir değer bekliyor"; return {}; }
            return argv[++i];
        };
        if (a == "-h" || a == "--help") o.help = true;
        else if (a == "--diag") o.diag = true;
        else if (a == "--crash-test") o.crashTest = true;
        else if (a == "--headless") o.headless = true;
        else if (a == "--ui-test") o.uiTest = true;
        else if (a == "--frames") o.frames = std::atoi(next().c_str());
        else if (a == "-m" || a == "--multiplier") {
            const std::string v = next();
            if (v == "auto" || v == "ekran") {
                o.targetFps = -1.0;  // adaptive: follow the display refresh rate
                o.settings.multiplier = kMaxMultiplier;
            } else {
                o.settings.multiplier = std::atoi(v.c_str());
            }
        } else if (a == "--target") {
            const std::string v = next();
            o.targetFps = (v == "refresh" || v == "ekran") ? -1.0 : std::atof(v.c_str());
            if (o.targetFps == 0.0 || o.targetFps > 1000.0) err = "--target refresh|FPS bekliyor";
            o.settings.multiplier = kMaxMultiplier;
        }
        else if (a == "-b" || a == "--backend") { if (!parseBackend(next(), o.settings.backend)) err = "geçersiz backend"; }
        else if (a == "-q" || a == "--quality") { if (!parseQuality(next(), o.settings.quality)) err = "geçersiz kalite"; }
        else if (a == "--scene") { if (!parseScene(next(), o.scene)) err = "geçersiz sahne"; }
        else if (a == "--fps") o.fps = std::atof(next().c_str());
        else if (a == "--adapter") {
            const std::string v = next();
            o.settings.adapterIndex = (v == "warp") ? kAdapterWarp : std::atoi(v.c_str());
        } else if (a == "--capture") {
            o.capture = next();
        } else if (a == "--list-windows") {
            o.listWindows = true;
        } else if (a == "--always-show") {
            o.alwaysShow = true;
        } else if (a == "--no-counter") {
            o.noCounter = true;
        } else if (a == "--flow") {
            const std::string v = next();
            if (v == "auto") o.settings.flowLevel = -1;
            else if (v == "100") o.settings.flowLevel = 0;
            else if (v == "50") o.settings.flowLevel = 1;
            else if (v == "25") o.settings.flowLevel = 2;
            else if (v == "12" || v == "12.5") o.settings.flowLevel = 3;
            else err = "--flow auto|100|50|25|12 bekliyor";
        } else if (a == "--vblank") {
            const std::string v = next();
            o.vblankLock = v == "on" ? 1 : (v == "off" ? 0 : -1);
        } else if (a == "--sync-gpu") {
            o.syncGpu = true;
        } else if (a == "--hdr") {
            const std::string v = next();
            if (v == "auto") o.hdr = -1;
            else if (v == "on") o.hdr = 1;
            else if (v == "off") o.hdr = 0;
            else err = "--hdr auto|on|off bekliyor";
        } else if (a == "--capture-api") {
            const std::string v = next();
            if (v == "auto") o.captureApi = 0;
            else if (v == "wgc") o.captureApi = 1;
            else if (v == "dxgi") o.captureApi = 2;
            else err = "--capture-api auto|wgc|dxgi bekliyor";
        } else if (a == "--neural") {
            const std::string v = next();
            if (v == "on") o.settings.neuralRefine = true;
            else if (v == "off") o.settings.neuralRefine = false;
            else err = "--neural on|off bekliyor";
        } else if (a == "--fallback") {
            const std::string v = next();
            if (v == "off") o.settings.fallbackStrength = 0.0f;
            else if (v == "normal") o.settings.fallbackStrength = 0.5f;
            else if (v == "high") o.settings.fallbackStrength = 1.0f;
            else err = "--fallback off|normal|high bekliyor";
        } else if (a == "--hud-protect") {
            const std::string v = next();
            if (v == "on") o.settings.hudProtection = true;
            else if (v == "off") o.settings.hudProtection = false;
            else err = "--hud-protect on|off bekliyor";
        } else if (a == "--hud") {
            // Static region in percent of the window: x,y,w,h (e.g. a minimap: 80,75,18,22).
            float x = 0, y = 0, w = 0, h = 0;
            if (std::sscanf(next().c_str(), "%f,%f,%f,%f", &x, &y, &w, &h) != 4 || w <= 0 || h <= 0)
                err = "--hud x,y,g,y (yüzde) bekliyor";
            else if (o.settings.hudRectCount >= FGSettings::kMaxHudRects)
                err = "en fazla 4 --hud bölgesi";
            else
                o.settings.hudRects[o.settings.hudRectCount++] = {x / 100.0f, y / 100.0f, (x + w) / 100.0f, (y + h) / 100.0f};
#if defined(GARLYFG_HAS_LIVE)
        } else if (a == "--latency") {
            const std::string v = next();
            if (v == "low" || v == "dusuk") o.latency = LatencyMode::Low;
            else if (v == "balanced" || v == "dengeli") o.latency = LatencyMode::Balanced;
            else if (v == "smooth" || v == "puruzsuz") o.latency = LatencyMode::Smooth;
            else if (v == "ultra") o.latency = LatencyMode::Ultra;
            else err = "--latency low|balanced|smooth|ultra bekliyor";
#endif
        } else if (a == "--seconds") {
            o.seconds = std::atof(next().c_str());
        } else if (a == "--res") {
            const std::string v = next();
            if (std::sscanf(v.c_str(), "%dx%d", &o.width, &o.height) != 2) err = "--res GENxYÜK bekliyor";
        } else {
            err = "bilinmeyen argüman: " + a;
        }
        if (!err.empty()) return false;
    }
    o.settings.multiplier = std::clamp(o.settings.multiplier, kMinMultiplier, kMaxMultiplier);
    return true;
}

void printHelp() {
    std::cout <<
        "GarlyFG " GARLYFG_VERSION_STRING " - her ekran kartında çalışan Frame Generation (2x-4x)\n\n"
        "Kullanım: garlyfg [seçenekler]\n"
        "  (seçenek yok)            interaktif terminal arayüzü\n"
        "  --headless               arayüzsüz çalıştır, istatistikleri yazdır\n"
        "  --diag                   tanı raporu yaz (sürüm, GPU, HAGS/HDR, ayarlar, profiller, log, çökme dökümleri)\n"
        "  --ui-test                arayüzü ekransız ~2 sn çalıştırıp metin olarak dök\n"
        "  --frames N               headless modda gerçek kare sayısı (varsayılan 120)\n"
        "  -b, --backend B          auto | cpu | d3d11\n"
        "  --adapter N|warp         GPU adaptör indeksi (fg_gpuinfo ile listele)\n"
        "  -m, --multiplier N       2 | 3 | 4 | auto (oyun modu: ekran tazelemesine uyarla)\n"
        "  -q, --quality Q          performance | balanced | quality\n"
        "  --scene S                objects | pan | rotate | fast | scenecut\n"
        "  --fps F                  temel (gerçek) FPS, varsayılan 30\n"
        "  --res GENxYÜK            demo çözünürlüğü, varsayılan 1280x720\n\n"
        "Oyun modu (gerçek pencere yakalama + overlay, D3D11):\n"
        "  --list-windows           yakalanabilir pencereleri listele\n"
        "  --capture METİN          başlığı/işlem adı METİN içeren pencereye Frame Gen uygula\n"
        "  --seconds N              N saniye sonra dur (varsayılan: pencere kapanana kadar)\n"
        "  --no-counter             overlay'deki GarlyFG FPS sayacını gizle\n"
        "  --latency M              low (varsayılan) | balanced | smooth | ultra (tahmin: gerçek kare hemen, ara kareler ileri tahmin)\n"
        "  --flow F                 auto (varsayılan) | 100 | 50 | 25 | 12  akış ölçeği (%)\n"
        "  --target T               refresh | FPS  hedef FPS modu: kesirli çarpanla sabit çıkış (ör. 47 -> 200)\n"
        "  --vblank V               off (varsayılan) | on  ekran tazelemesine kilitli sunum (deneysel)\n"
        "  --sync-gpu               her aşamada GPU'yu bekle (ölçüm için; gecikmeyi artırır)\n"
        "  --capture-api A          auto (varsayılan, WGC) | wgc | dxgi  yakalama arka ucu (dxgi: overlay kayıt yazılımlarında da görünmez)\n"
        "  --hdr H                  auto (varsayılan: monitör HDR ise) | on | off  scRGB (FP16) yakalama ve sunum\n"
        "  --neural on|off          deneysel nöral iyileştirme (küçük CNN, SDR, varsayılan kapalı)\n"
        "  --fallback F             off (varsayılan) | normal | high  hareketin güvenilmez olduğu yerde en yakın gerçek kareye yaklaş\n"
        "  --hud-protect on|off     sabit HUD / altyazı koruması (varsayılan açık)\n"
        "  --hud x,y,g,y            her zaman sabit tutulacak bölge, pencerenin yüzdesi (ör. mini harita 80,75,18,22; en fazla 4)\n"
        "  --always-show            oyun önde değilken de overlay'i göster (test için)\n\n"
        "Oyundayken: Ctrl+Alt+G Frame Gen aç/kapat, Ctrl+Alt+M çarpanı değiştir.\n"
        "Arayüz tuşları: Enter OYUN MODU (pencere seç → Enter), O oyun modunu durdur, A gelişmiş ayarlar, D demo,\n"
        "                Yukarı/Aşağı seç, Sol/Sağ değiştir,\n"
        "                B benchmark, K kalite testi, S ağır çekim, P duraklat, Q çıkış\n";
}

#if defined(GARLYFG_HAS_LIVE)
int runListWindows() {
    const auto list = listCaptureWindows();
    std::printf("%zu yakalanabilir pencere:\n", list.size());
    for (const auto& w : list)
        std::printf("  %-48.48s  %-22.22s  %dx%d\n", w.title.c_str(), w.process.c_str(), w.width, w.height);
    return 0;
}

std::atomic<bool> g_ctrlC{false};

int runCapture(const CliOptions& o) {
    const CaptureWindowInfo win = findCaptureWindow(o.capture);
    if (!win.hwnd) {
        std::fprintf(stderr, "HATA: '%s' içeren pencere bulunamadı (--list-windows ile listele)\n", o.capture.c_str());
        return 1;
    }
    LiveConfig cfg;
    cfg.settings = o.settings;
    cfg.hwnd = win.hwnd;
    cfg.alwaysShow = o.alwaysShow;
    cfg.latency = o.latency;
    cfg.asyncGpu = !o.syncGpu;
    cfg.vblankLock = o.vblankLock;
    cfg.targetFps = o.targetFps;
    cfg.captureApi = o.captureApi;
    cfg.hdr = o.hdr;
    cfg.showCounter = !o.noCounter;
    LiveSession live;
    std::string err;
    if (!live.start(cfg, &err)) {
        std::fprintf(stderr, "HATA: %s\n", err.c_str());
        return 1;
    }
    const std::string modeText = o.targetFps < 0   ? std::string("ekrana uyarla")
                                 : o.targetFps > 0 ? "hedef " + std::to_string(static_cast<int>(o.targetFps)) + " FPS"
                                                   : std::to_string(o.settings.multiplier) + "x";
    std::printf("Oyun modu: '%s' (%s, %dx%d) | %s | Ctrl+C ile dur\n", win.title.c_str(), win.process.c_str(),
                win.width, win.height, modeText.c_str());
    if (o.captureApi == 2)
        std::printf("Not: DXGI yakalamada overlay ekran yakalamadan hariç tutulur; OBS / Xbox Game Bar gibi kayıt "
                    "yazılımları üretilen kareleri göremez. Kayıt için --capture-api wgc kullanın.\n");
    SetConsoleCtrlHandler([](DWORD) -> BOOL { g_ctrlC = true; return TRUE; }, TRUE);
    const double start = nowSeconds();
    double sumCapture = 0, sumOutput = 0;
    int samples = 0;
    std::string lastWarning;
    while (live.running() && !g_ctrlC && (o.seconds <= 0 || nowSeconds() - start < o.seconds)) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        const LiveStats s = live.stats();
        std::printf("  [%5.1fs] gerçek %5.1f FPS -> çıkış %6.1f FPS | ekran %3.0f Hz | hareket %.2f ms | ara kare %.2f ms"
                    " | gecikme %5.1f ms (ekran %5.1f) | present %.2f ms | akış %s | oran %.2fx | %s\n",
                    nowSeconds() - start, s.captureFps, s.outputFps, s.refreshHz, s.motionMs, s.interpMs, s.latencyMs,
                    s.displayLatencyMs,
                    s.presentMs, flowLevelName(s.flowLevel), s.ratio, s.status.c_str());
        if (!s.warning.empty() && warningKind(s.warning) != warningKind(lastWarning))
            std::printf("  UYARI: %s\n", s.warning.c_str());
        lastWarning = s.warning;
        std::fflush(stdout);
        if (s.captureFps > 0) {
            sumCapture += s.captureFps;
            sumOutput += s.outputFps;
            ++samples;
        }
    }
    const LiveStats s = live.stats();
    live.stop();
    if (!s.error.empty()) {
        std::fprintf(stderr, "HATA: %s\n", s.error.c_str());
        return 1;
    }
    std::printf("\nÖzet: %llu gerçek, %llu üretilmiş kare | ort. gerçek %.1f FPS -> çıkış %.1f FPS | "
                "atlanan yakalama %llu | sahne kesmesi %llu | cihaz %s | GPU önceliği %+d | vblank %s (%d çakışma) | "
                "yakalama %s%s | HAGS %s%s | yeniden kurulum %d\n",
                static_cast<unsigned long long>(s.realFrames), static_cast<unsigned long long>(s.generatedFrames),
                samples ? sumCapture / samples : 0.0, samples ? sumOutput / samples : 0.0,
                static_cast<unsigned long long>(s.droppedCaptures), static_cast<unsigned long long>(s.sceneCuts),
                s.device.c_str(), s.gpuPriority, s.vblankLocked ? "kilitli" : "serbest", s.displayDrops,
                s.captureApi.c_str(), s.hdr ? " HDR" : "", s.hags < 0 ? "?" : (s.hags ? "açık" : "kapalı"),
                s.crossAdapter ? (" | çift GPU (ekran: " + s.displayGpu + ")").c_str() : "", s.recoveries);
    return 0;
}
#endif

int runHeadless(const CliOptions& o) {
    FrameGenerator gen;
    std::string err;
    if (!gen.initialize(o.width, o.height, o.settings, &err)) {
        std::cerr << "HATA: " << err << "\n";
        return 1;
    }
    std::cout << "GarlyFG headless | " << gen.interpolator()->name() << " | " << gen.interpolator()->deviceName()
              << "\n" << o.width << "x" << o.height << " | " << gen.multiplier() << "x | sahne " << toString(o.scene)
              << " | kalite " << toString(o.settings.quality) << "\n";
    ThreadPool pool;
    SyntheticScene scene(o.scene, o.width, o.height, 11);
    ImageRGBA8 frame;
    std::vector<OutputFrame> outs;
    double motion = 0, gen_ = 0, submit = 0;
    int counted = 0, generated = 0, cuts = 0;
    for (int n = 0; n < o.frames; ++n) {
        scene.render(n, frame, &pool);
        outs.clear();
        gen.submit(frame, n / o.fps, outs);
        for (auto& f : outs) generated += f.generated ? 1 : 0;
        if (n == 0) continue;
        motion += gen.lastStats().motionMs;
        gen_ += gen.lastGenerateMs();
        submit += gen.lastSubmitMs();
        cuts += gen.lastStats().sceneChange ? 1 : 0;
        ++counted;
        if (n % 30 == 0) {
            std::printf("  kare %4d | hareket %6.2f ms | üretim %6.2f ms | toplam %6.2f ms\n", n, motion / counted,
                        gen_ / counted, submit / counted);
        }
    }
    if (counted == 0) return 0;
    const double perReal = (motion + gen_) / counted;
    std::printf("\nÖzet: %d gerçek kare, %d üretilmiş kare, %d sahne kesmesi\n", o.frames, generated, cuts);
    std::printf("  hareket tahmini : %.3f ms / gerçek kare\n", motion / counted);
    std::printf("  ara kare üretimi: %.3f ms / üretilmiş kare\n", gen_ / counted / std::max(1, gen.multiplier() - 1));
    std::printf("  iş yükü         : %.3f ms / gerçek kare -> max temel FPS ~ %.0f (çıkış ~ %.0f)\n", perReal,
                1000.0 / std::max(perReal, 1e-3), 1000.0 / std::max(perReal, 1e-3) * gen.multiplier());
    std::printf("  toplam (okuma)  : %.3f ms / gerçek kare\n", submit / counted);
    return 0;
}

// ---------------------------------------------------------------------------

// The first kBasicOptCount options are what a player needs; the rest (demo / developer) appear with A.
enum Opt {
    kMultiplier, kQuality, kFlow, kLatency, kCounter, kSceneDetect, kAdapter,  // basic
    kBackend, kScene, kFps, kRes, kSlowmo, kHud, kFallback, kCaptureApi, kNeural,  // advanced
    kOptCount
};
constexpr int kBasicOptCount = 7;
// Stable keys for the settings file (one per Opt, same order).
const char* const kOptKeys[kOptCount] = {"carpan", "kalite", "akis", "gecikme", "sayac", "kesme", "gpu",
                                         "backend", "sahne", "fps", "cozunurluk", "agircekim", "hud", "fallback", "yakalama", "noral"};

#if defined(_WIN32)
// Global hotkeys (work while the game has focus): Ctrl+Alt+G toggles Frame Gen on the foreground
// window, Ctrl+Alt+M cycles the multiplier. Runs its own message loop thread.
class HotkeyListener {
public:
    enum class Kind { Toggle, Multiplier };
    struct Event {
        Kind kind;
        HWND foreground;
    };

    ~HotkeyListener() { stop(); }

    void start() {
        thread_ = std::thread([this] {
            tid_ = GetCurrentThreadId();
            okToggle_ = RegisterHotKey(nullptr, 1, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'G') != 0;
            okMult_ = RegisterHotKey(nullptr, 2, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'M') != 0;
            ready_ = true;
            MSG msg;
            while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
                if (msg.message != WM_HOTKEY) continue;
                std::lock_guard<std::mutex> lk(mutex_);
                events_.push_back({msg.wParam == 1 ? Kind::Toggle : Kind::Multiplier, GetForegroundWindow()});
            }
            UnregisterHotKey(nullptr, 1);
            UnregisterHotKey(nullptr, 2);
        });
        while (!ready_) std::this_thread::yield();
    }

    void stop() {
        if (!thread_.joinable()) return;
        PostThreadMessageW(tid_, WM_QUIT, 0, 0);
        thread_.join();
    }

    bool poll(Event& e) {
        std::lock_guard<std::mutex> lk(mutex_);
        if (events_.empty()) return false;
        e = events_.front();
        events_.pop_front();
        return true;
    }

    bool toggleRegistered() const { return okToggle_; }
    bool multiplierRegistered() const { return okMult_; }

private:
    std::thread thread_;
    std::atomic<DWORD> tid_{0};
    std::atomic<bool> ready_{false}, okToggle_{false}, okMult_{false};
    std::mutex mutex_;
    std::deque<Event> events_;
};
#endif

std::string settingsPath() {
    const char* appdata = std::getenv("APPDATA");
    if (!appdata) return "garlyfg_ayarlar.ini";
    return std::string(appdata) + "/GarlyFG/ayarlar.ini";
}

// Per-game profile (Phase 18): %APPDATA%/GarlyFG/profiller/<exe>.ini
std::string profilePath(const std::string& exe) {
    const std::string settings = settingsPath();
    return settings.substr(0, settings.find_last_of('/')) + "/profiller/" + exe + ".ini";
}

bool fileExists(const std::string& p) {
    std::FILE* f = std::fopen(p.c_str(), "r");
    if (!f) return false;
    std::fclose(f);
    return true;
}

struct Option {
    const char* label;
    std::vector<std::string> values;
    int index = 0;
};

class App {
public:
    explicit App(const CliOptions& cli, bool loadSaved = false) {
        // Software rasterizers (Microsoft Basic Render Driver / WARP) are not real GPUs: hide them.
        for (const auto& a : enumerateAdapters())
            if (!a.software) adapters_.push_back(a);
        buildOptions(cli);
#if defined(GARLYFG_HAS_LIVE)
        // First run (no settings file yet): show the setup hints (Phase 18).
        if (loadSaved && !fileExists(settingsPath())) wizard_ = true;
        if (loadSaved) hints_ = querySystemHints();
#endif
        if (loadSaved) loadSettings();
        log("GarlyFG " GARLYFG_VERSION_STRING " hazır · " + std::to_string(adapters_.size()) + " ekran kartı.");
#if defined(GARLYFG_HAS_LIVE)
        hotkeys_.start();
        if (hotkeys_.toggleRegistered())
            log("Oyundayken Ctrl+Alt+G: Frame Gen aç/kapat · Ctrl+Alt+M: çarpanı değiştir. (Konsola geçmeniz gerekmez.)");
        else
            log("UYARI: Ctrl+Alt+G kısayolu başka bir program tarafından kullanılıyor; Enter ile pencere seçin.");
        log("Ya da burada Enter → oyun penceresini seçin → Enter.");
#else
        log("Enter ile sentetik demoyu başlat.");
#endif
    }
    ~App() {
        demo_.stop();
#if defined(GARLYFG_HAS_LIVE)
        live_.stop();
#endif
        if (task_.joinable()) task_.join();
        if (logFile_) std::fclose(logFile_);
    }

    bool quit() const { return quit_; }

#if defined(GARLYFG_HAS_LIVE)
    // --- game mode (live capture + overlay) ------------------------------------
    void openPicker() {
        windows_ = listCaptureWindows();
        pickSel_ = guessGameWindow(windows_);
        picker_ = true;
        std::string msg = std::to_string(windows_.size()) + " pencere bulundu. ↑↓ seç, Enter başlat, R yenile, Esc kapat.";
        if (!windows_.empty()) msg += " Önerilen: " + windows_[pickSel_].title;
        log(msg);
    }

    // Pre-select the most likely game: the largest window whose process is not a known desktop app.
    static int guessGameWindow(const std::vector<CaptureWindowInfo>& list) {
        static const char* kNotGames[] = {
            "windowsterminal", "explorer", "claude", "opera", "chrome", "msedge", "firefox", "brave", "kimi",
            "msiafterburner", "rtss", "discord", "spotify", "steam", "steamwebhelper", "epicgameslauncher", "code",
            "devenv", "cmd", "powershell", "pwsh", "conhost", "taskmgr", "notepad", "garlyfg", "obs64", "telegram",
            "whatsapp", "applicationframehost", "systemsettings", "textinputhost", "nvidia app", "nvcontainer"};
        int best = 0;
        long long bestArea = -1;
        for (int i = 0; i < static_cast<int>(list.size()); ++i) {
            std::string p = list[i].process;
            for (auto& ch : p) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (p.size() > 4 && p.compare(p.size() - 4, 4, ".exe") == 0) p.resize(p.size() - 4);
            bool known = false;
            for (const char* k : kNotGames) known = known || p == k;
            const long long area = static_cast<long long>(list[i].width) * list[i].height;
            if (!known && area > bestArea) {
                bestArea = area;
                best = i;
            }
        }
        return best;
    }

    bool liveRunning() const { return live_.running(); }

    void startLive(uintptr_t hwnd, const std::string& title) {
        demo_.stop();
        // Game profile: a new game loads its saved options (Phase 18).
        const std::string exe = windowProcessName(hwnd);
        if (!exe.empty() && exe != liveProcess_) {
            liveProcess_ = exe;
            autoStart_ = false;
            if (fileExists(profilePath(exe))) {
                loadSettingsFrom(profilePath(exe));
                log("Profil yüklendi: " + exe + (autoStart_ ? " (otomatik başlatma açık)" : ""));
            }
        }
        LiveConfig cfg;
        cfg.settings = currentSettings();
        cfg.hwnd = hwnd;
        cfg.showCounter = options_[kCounter].index == 0;
        cfg.latency = static_cast<LatencyMode>(options_[kLatency].index);
        cfg.targetFps = adaptiveMode() ? -1.0 : 0.0;
        cfg.captureApi = options_[kCaptureApi].index;
        std::string err;
        lastLiveError_.clear();
        lastLiveWarning_.clear();
        if (!live_.start(cfg, &err)) {
            log("HATA: oyun modu başlatılamadı: " + err);
            return;
        }
        liveHwnd_ = hwnd;
        liveTitle_ = title;
        saveProfile();
        log("Oyun modu: '" + title + "' · " +
            (adaptiveMode() ? std::string("ekrana uyarla") : std::to_string(cfg.settings.multiplier) + "x") +
            ". Oyun penceresine geçin; overlay oyun öndeyken görünür.");
    }

    void stopLive() {
        live_.stop();
        liveHwnd_ = 0;
        autoSuppress_ = liveProcess_;  // do not auto-start it again while it stays in front
        log("Oyun modu durduruldu.");
    }

    void handleHotkey(const HotkeyListener::Event& e) {
        if (e.kind == HotkeyListener::Kind::Multiplier) {
            changeOption(kMultiplier, +1);
            log("Ctrl+Alt+M: çarpan " + options_[kMultiplier].values[options_[kMultiplier].index]);
            return;
        }
        if (live_.running()) {
            log("Ctrl+Alt+G: oyun modu kapatılıyor.");
            stopLive();
            return;
        }
        // Start on whatever window the player is looking at, if it is capturable (not our console).
        for (const auto& w : listCaptureWindows()) {
            if (reinterpret_cast<HWND>(w.hwnd) != e.foreground) continue;
            std::string proc = w.process;
            for (auto& ch : proc) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (proc == "windowsterminal.exe" || proc == "conhost.exe" || proc == "openconsole.exe") break;
            startLive(w.hwnd, w.title);
            return;
        }
        log("Ctrl+Alt+G: önde bir oyun penceresi yok. Önce oyuna geçin, sonra Ctrl+Alt+G'ye basın.");
    }

    bool handlePickerKey(const KeyEvent& ev) {
        if (!picker_) return false;
        const int n = static_cast<int>(windows_.size());
        switch (ev.key) {
            case Key::Up: if (n) pickSel_ = (pickSel_ + n - 1) % n; break;
            case Key::Down:
            case Key::Tab: if (n) pickSel_ = (pickSel_ + 1) % n; break;
            case Key::Escape: picker_ = false; break;
            case Key::Enter:
                if (n) {
                    picker_ = false;
                    startLive(windows_[pickSel_].hwnd, windows_[pickSel_].title);
                }
                break;
            case Key::Char:
                if (std::tolower(static_cast<unsigned char>(ev.ch)) == 'r') openPicker();
                if (std::tolower(static_cast<unsigned char>(ev.ch)) == 'q' ||
                    std::tolower(static_cast<unsigned char>(ev.ch)) == 'o')
                    picker_ = false;
                break;
            default: break;
        }
        return true;
    }
#else
    bool liveRunning() const { return false; }
#endif

    void handleKey(const KeyEvent& ev) {
#if defined(GARLYFG_HAS_LIVE)
        if (wizard_) {  // any key closes the setup hints
            wizard_ = false;
            saveSettings();
            return;
        }
        if (handlePickerKey(ev)) return;
        if (ev.key == Key::Char && std::tolower(static_cast<unsigned char>(ev.ch)) == 'y') {
            hints_ = querySystemHints();
            wizard_ = true;
            return;
        }
        if (ev.key == Key::Char && std::tolower(static_cast<unsigned char>(ev.ch)) == 't' && live_.running()) {
            autoStart_ = !autoStart_;
            saveProfile();
            log(liveProcess_ + ": otomatik başlatma " + (autoStart_ ? "açık (oyun öne gelince oyun modu başlar)" : "kapalı"));
            return;
        }
        // Enter = the main action: apply Frame Gen to a real game. O stops (or also starts) it.
        if (ev.key == Key::Enter) {
            if (live_.running()) log("Oyun modu zaten çalışıyor. Durdurmak için O tuşuna basın.");
            else openPicker();
            return;
        }
        if (ev.key == Key::Char && std::tolower(static_cast<unsigned char>(ev.ch)) == 'o') {
            if (live_.running()) stopLive();
            else openPicker();
            return;
        }
#endif
        switch (ev.key) {
            case Key::Up: selected_ = (selected_ + visibleOptCount() - 1) % visibleOptCount(); break;
            case Key::Down:
            case Key::Tab: selected_ = (selected_ + 1) % visibleOptCount(); break;
            case Key::Left: changeOption(selected_, -1); break;
            case Key::Right: changeOption(selected_, +1); break;
            case Key::Enter: toggleDemo(); break;
            case Key::Escape: quit_ = true; break;
            case Key::Char:
                switch (std::tolower(static_cast<unsigned char>(ev.ch))) {
                    case 'q': quit_ = true; break;
                    case 'd': toggleDemo(); break;
                    case 'a':
                        advanced_ = !advanced_;
                        if (selected_ >= visibleOptCount()) selected_ = 0;
                        saveSettings();
                        break;
#if defined(GARLYFG_HAS_LIVE)
                    case 'f':
                        changeOption(kCounter, +1);
                        log(options_[kCounter].index == 0 ? "Overlay FPS sayacı açık." : "Overlay FPS sayacı kapalı.");
                        break;
#endif
                    case 'b': runBenchmark(); break;
                    case 'k': runQuality(); break;
                    case 's': changeOption(kSlowmo, +1); break;
                    case 'm': changeOption(kMultiplier, +1); break;
                    case 'p': paused_ = !paused_; log(paused_ ? "Önizleme duraklatıldı." : "Önizleme devam ediyor."); break;
                    default: break;
                }
                break;
            default: break;
        }
    }

    void startDemo() {
        DemoConfig cfg = currentConfig();
        demo_.start(cfg, previewW_, previewH_);
        shown_ = 0;
        fpsWindowStart_ = nowSeconds();
        fpsWindowFrames_ = 0;
        nextShow_ = 0;
        history_.clear();
        lastReal_ = -1;
        current_ = PreviewFrame{};
        log("Demo başladı: " + std::to_string(cfg.width) + "x" + std::to_string(cfg.height) + ", " +
            std::to_string(cfg.settings.multiplier) + "x, " + options_[kScene].values[options_[kScene].index] + ", " +
            options_[kFps].values[options_[kFps].index] + " FPS temel");
    }

    void tick(double now) {
#if defined(GARLYFG_HAS_LIVE)
        HotkeyListener::Event hk;
        while (hotkeys_.poll(hk)) handleHotkey(hk);
        // Auto start (Phase 18): a game whose profile has "otobaslat" comes to the front.
        if (!live_.running() && !picker_ && now - lastAutoScan_ > 2.0) {
            lastAutoScan_ = now;
            const uintptr_t fgw = foregroundWindow();
            const std::string exe = fgw ? windowProcessName(fgw) : std::string();
            if (exe != autoSuppress_) autoSuppress_.clear();
            if (!exe.empty() && exe != autoSuppress_ && fileExists(profilePath(exe))) {
                bool on = false;
                if (std::FILE* f = std::fopen(profilePath(exe).c_str(), "r")) {
                    char line[128];
                    while (std::fgets(line, sizeof(line), f)) on = on || std::string(line).rfind("otobaslat=1", 0) == 0;
                    std::fclose(f);
                }
                if (on) {
                    const CaptureWindowInfo wi = windowInfo(fgw);
                    log("Otomatik başlatma: " + exe);
                    startLive(fgw, wi.title);
                }
            }
        }
        {
            const LiveStats ls = live_.stats();
            if (!ls.error.empty() && ls.error != lastLiveError_) {
                lastLiveError_ = ls.error;
                log("HATA: " + ls.error);
            }
            if (warningKind(ls.warning) != warningKind(lastLiveWarning_)) {
                lastLiveWarning_ = ls.warning;
                if (!ls.warning.empty()) log("UYARI: " + ls.warning);
            }
            if (liveHwnd_ && !live_.running()) {
                liveHwnd_ = 0;
                log("Oyun modu sona erdi: " + ls.status);
            }
            if (live_.running() && ls.realFrames != lastLiveReal_) {
                lastLiveReal_ = ls.realFrames;
                liveHistory_.push_back(static_cast<float>(ls.motionMs + ls.interpMs * std::max(0.0, ls.ratio - 1.0)));
                if (liveHistory_.size() > 200) liveHistory_.pop_front();
            }
        }
#endif
        const DemoStats st = demo_.stats();
        if (!st.error.empty() && st.error != lastError_) {
            lastError_ = st.error;
            log("HATA: " + st.error);
        }
        if (st.realFrames != lastReal_ && st.realFrames > 1) {
            lastReal_ = st.realFrames;
            history_.push_back(static_cast<float>(st.submitMs));
            if (history_.size() > 200) history_.pop_front();
        }
        if (!demo_.running() || paused_) {
            nextShow_ = 0;
            return;
        }
        const double interval = slowmoFactor() / (baseFps() * multiplier());
        if (nextShow_ == 0) nextShow_ = now;
        while (now >= nextShow_) {
            PreviewFrame f;
            if (!demo_.popFrame(f)) {
                ++underflows_;
                nextShow_ = now + interval * 0.25;
                break;
            }
            current_ = std::move(f);
            ++shown_;
            ++fpsWindowFrames_;
            nextShow_ += interval;
            if (now - nextShow_ > 0.25) nextShow_ = now;  // too far behind: resync
        }
        if (now - fpsWindowStart_ >= 1.0) {
            effectiveFps_ = fpsWindowFrames_ / (now - fpsWindowStart_) * slowmoFactor();
            fpsWindowFrames_ = 0;
            fpsWindowStart_ = now;
        }
    }

    void draw(Canvas& c) {
        const int W = c.width(), H = c.height();
        c.clear(theme::kBg);
        drawTitle(c, W);
        const int leftW = std::min(44, std::max(36, W / 3));
        const int logH = std::max(5, std::min(8, H / 6));
        const int mainH = H - 2 - logH;
        const int setH = visibleOptCount() + 4;
        drawSettings(c, 0, 1, leftW, setH);
        drawAdapters(c, 0, 1 + setH, leftW, mainH - setH);
        const int rx = leftW, rw = W - leftW;
        const int statsH = 13;
        const int prevH = std::max(6, mainH - statsH);
#if defined(GARLYFG_HAS_LIVE)
        if (wizard_) {
            drawWizard(c, rx, 1, rw, prevH);
            drawStats(c, rx, 1 + prevH, rw, mainH - prevH);
        } else if (picker_) {
            drawPicker(c, rx, 1, rw, prevH);
            drawStats(c, rx, 1 + prevH, rw, mainH - prevH);
        } else if (live_.running()) {
            drawLive(c, rx, 1, rw, prevH);
            drawLiveStats(c, rx, 1 + prevH, rw, mainH - prevH);
        } else
#endif
        {
            drawPreview(c, rx, 1, rw, prevH);
            drawStats(c, rx, 1 + prevH, rw, mainH - prevH);
        }
        drawLog(c, 0, 1 + mainH, W, logH);
        drawHelp(c, H - 1, W);
    }

    void log(const std::string& s) {
        std::lock_guard<std::mutex> lk(logMutex_);
        logs_.push_back(s);
        while (logs_.size() > 100) logs_.pop_front();
        // Mirror to %LOCALAPPDATA%/GarlyFG/garlyfg.log so problems can be reported after the fact.
        if (!logFile_) {
            const char* base = std::getenv("LOCALAPPDATA");
            const std::string dir = std::string(base ? base : ".") + "/GarlyFG";
#if defined(_WIN32)
            CreateDirectoryA(dir.c_str(), nullptr);
#endif
            logFile_ = std::fopen((dir + "/garlyfg.log").c_str(), "w");
        }
        if (logFile_) {
            std::fprintf(logFile_, "[%9.3f] %s\n", nowSeconds() - logStart_, s.c_str());
            std::fflush(logFile_);
        }
    }

    DemoRunner& demo() { return demo_; }

private:
    void buildOptions(const CliOptions& cli) {
        options_.resize(kOptCount);
        options_[kBackend] = {"Backend", {"Otomatik", "CPU"}, 0};
#if defined(GARLYFG_HAS_D3D11)
        options_[kBackend].values.push_back("D3D11 (GPU)");
#endif
        if (cli.settings.backend == BackendType::CPU) options_[kBackend].index = 1;
        if (cli.settings.backend == BackendType::D3D11 && options_[kBackend].values.size() > 2) options_[kBackend].index = 2;

        // Frame generation GPU (Phase 15): may differ from the GPU driving the monitor (dual GPU).
        options_[kAdapter] = {"FG GPU'su", {"Otomatik"}, 0};
        for (size_t i = 0; i < adapters_.size(); ++i) {
            options_[kAdapter].values.push_back(adapters_[i].name);
            if (adapters_[i].index == cli.settings.adapterIndex) options_[kAdapter].index = static_cast<int>(i) + 1;
        }
        options_[kLatency] = {"Gecikme", {"Düşük", "Dengeli", "Pürüzsüz", "Ultra (tahmin)"}, 0};
        options_[kFlow] = {"Akış ölçeği", {"Otomatik", "%100", "%50", "%25", "%12.5"},
                           cli.settings.flowLevel < 0 ? 0 : std::min(cli.settings.flowLevel, 3) + 1};
        options_[kCounter] = {"FPS sayacı", {"Açık", "Kapalı"}, cli.noCounter ? 1 : 0};

        // "Ekrana uyarla" (Phase 10): fractional multiplier that fills the display refresh (game mode).
        options_[kMultiplier] = {"Çarpan", {"2x", "3x", "4x", "Ekrana uyarla"},
                                 cli.targetFps != 0.0 ? 3 : cli.settings.multiplier - 2};
        options_[kQuality] = {"Kalite", {"Performans", "Dengeli", "Kalite"}, static_cast<int>(cli.settings.quality)};
        options_[kScene] = {"Sahne", {"Nesneler", "Kaydırma", "Dönme", "Hızlı hareket", "Sahne kesmesi"},
                            static_cast<int>(cli.scene)};
        options_[kFps] = {"Temel FPS", {"24", "30", "40", "45", "60"}, 1};
        for (size_t i = 0; i < options_[kFps].values.size(); ++i)
            if (std::atof(options_[kFps].values[i].c_str()) == cli.fps) options_[kFps].index = static_cast<int>(i);
        options_[kRes] = {"Çözünürlük", {"640x360", "1280x720", "1920x1080", "2560x1440"}, 1};
        for (size_t i = 0; i < options_[kRes].values.size(); ++i) {
            int w = 0, h = 0;
            std::sscanf(options_[kRes].values[i].c_str(), "%dx%d", &w, &h);
            if (w == cli.width && h == cli.height) options_[kRes].index = static_cast<int>(i);
        }
        options_[kSceneDetect] = {"Kesme algıla", {"Açık", "Kapalı"}, cli.settings.sceneChangeDetection ? 0 : 1};
        options_[kHud] = {"HUD koruma", {"Açık", "Kapalı"}, cli.settings.hudProtection ? 0 : 1};
        options_[kNeural] = {"Nöral iyileştirme", {"Kapalı", "Açık (deneysel)"}, cli.settings.neuralRefine ? 1 : 0};
        options_[kCaptureApi] = {"Yakalama", {"Otomatik (WGC)", "WGC", "DXGI (deneysel)"}, std::clamp(cli.captureApi, 0, 2)};
        options_[kFallback] = {"Hızlı hareket fallback", {"Kapalı", "Normal", "Yüksek"},
                               cli.settings.fallbackStrength <= 0.0f ? 0 : (cli.settings.fallbackStrength < 0.75f ? 1 : 2)};
        options_[kSlowmo] = {"Ağır çekim", {"Yok", "2x yavaş", "4x yavaş", "8x yavaş"}, 0};
        baseSettings_ = cli.settings;
    }

    double slowmoFactor() const { return static_cast<double>(1 << options_[kSlowmo].index); }
    double baseFps() const { return std::atof(options_[kFps].values[options_[kFps].index].c_str()); }
    // Adaptive mode previews as 4x in the offline demo.
    int multiplier() const { return std::min(options_[kMultiplier].index + 2, kMaxMultiplier); }
    bool adaptiveMode() const { return options_[kMultiplier].index == 3; }

    FGSettings currentSettings() const {
        FGSettings s = baseSettings_;
        s.multiplier = multiplier();
        s.quality = static_cast<QualityPreset>(options_[kQuality].index);
        const int b = options_[kBackend].index;
        s.backend = b == 0 ? BackendType::Auto : (b == 1 ? BackendType::CPU : BackendType::D3D11);
        const int a = options_[kAdapter].index;
        s.adapterIndex = (a == 0 || a > static_cast<int>(adapters_.size())) ? kAdapterAuto : adapters_[a - 1].index;
        s.sceneChangeDetection = options_[kSceneDetect].index == 0;
        s.hudProtection = options_[kHud].index == 0;
        s.neuralRefine = options_[kNeural].index == 1;
        s.fallbackStrength = options_[kFallback].index * 0.5f;
        s.flowLevel = options_[kFlow].index - 1;  // 0 = automatic (-1)
        return s;
    }

    DemoConfig currentConfig() const {
        DemoConfig cfg;
        cfg.settings = currentSettings();
        cfg.scene = static_cast<SceneType>(options_[kScene].index);
        cfg.baseFps = baseFps();
        std::sscanf(options_[kRes].values[options_[kRes].index].c_str(), "%dx%d", &cfg.width, &cfg.height);
        return cfg;
    }

    void changeOption(int opt, int dir) {
        Option& o = options_[opt];
        const int n = static_cast<int>(o.values.size());
        o.index = (o.index + dir + n) % n;
        saveSettings();
        const bool demoOnly = opt == kScene || opt == kFps || opt == kRes || opt == kSlowmo;
        if (opt != kSlowmo && demo_.running()) startDemo();  // apply immediately
#if defined(GARLYFG_HAS_LIVE)
        if (!demoOnly && live_.running()) startLive(liveHwnd_, liveTitle_);
#else
        (void)demoOnly;
#endif
    }

    int visibleOptCount() const { return advanced_ ? kOptCount : kBasicOptCount; }

    void saveSettings() const { writeSettings(settingsPath(), false); }
    void saveProfile() const {
        if (!liveProcess_.empty()) writeSettings(profilePath(liveProcess_), true);
    }

    void writeSettings(const std::string& path, bool profile) const {
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
        std::FILE* f = std::fopen(path.c_str(), "w");
        if (!f) return;
        for (int i = 0; i < kOptCount; ++i) std::fprintf(f, "%s=%d\n", kOptKeys[i], options_[i].index);
        if (profile) std::fprintf(f, "otobaslat=%d\n", autoStart_ ? 1 : 0);
        else std::fprintf(f, "gelismis=%d\n", advanced_ ? 1 : 0);
        std::fclose(f);
    }

    void loadSettings() { loadSettingsFrom(settingsPath()); }

    void loadSettingsFrom(const std::string& path) {
        std::FILE* f = std::fopen(path.c_str(), "r");
        if (!f) return;
        char line[128];
        while (std::fgets(line, sizeof(line), f)) {
            char key[64] = {};
            int value = 0;
            if (std::sscanf(line, "%63[^=]=%d", key, &value) != 2) continue;
            if (std::string(key) == "gelismis") advanced_ = value != 0;
            if (std::string(key) == "otobaslat") autoStart_ = value != 0;
            for (int i = 0; i < kOptCount; ++i)
                if (std::string(key) == kOptKeys[i] && value >= 0 && value < static_cast<int>(options_[i].values.size()))
                    options_[i].index = value;
        }
        std::fclose(f);
    }

    void toggleDemo() {
#if defined(GARLYFG_HAS_LIVE)
        // Enter must never stop the game mode by accident (users press it to "start").
        if (live_.running()) {
            log("Oyun modu zaten çalışıyor. Durdurmak için O tuşuna basın.");
            return;
        }
#endif
        if (demo_.running()) {
            demo_.stop();
            log("Demo durduruldu.");
        } else {
            startDemo();
        }
    }

    bool taskBusy() {
        if (taskBusy_) {
            log("Bir test zaten çalışıyor, lütfen bekleyin.");
            return true;
        }
        if (task_.joinable()) task_.join();
        return false;
    }

    void runBenchmark() {
        if (taskBusy()) return;
        const bool wasRunning = demo_.running();
        if (wasRunning) demo_.stop();
#if defined(GARLYFG_HAS_LIVE)
        if (live_.running()) stopLive();
#endif
        FGSettings s = currentSettings();
        taskBusy_ = true;
        log("Benchmark başlıyor (1920x1080, 2x/3x/4x)...");
        task_ = std::thread([this, s]() mutable {
            std::string err;
            auto fg = createAndInitialize(s, 1920, 1080, &err);
            if (!fg) {
                log("Benchmark hatası: " + err);
            } else {
                log("  " + fg->name() + " | " + fg->deviceName());
                ThreadPool pool;
                for (int m = 2; m <= 4; ++m) {
                    const BenchResult r = benchmark(*fg, m, fg->type() == BackendType::CPU ? 3 : 30, &pool);
                    char b[200];
                    std::snprintf(b, sizeof(b),
                                  "  %dx: hareket %.2f ms + ara kare %.2f ms x%d = %.2f ms -> maks %.0f temel / %.0f çıkış FPS",
                                  m, r.motionMs, r.interpMs, m - 1, r.perRealFrameMs, r.maxBaseFps, r.maxOutputFps);
                    log(b);
                }
            }
            log("Benchmark tamamlandı.");
            taskBusy_ = false;
        });
    }

    void runQuality() {
        if (taskBusy()) return;
        FGSettings s = currentSettings();
        const SceneType scene = static_cast<SceneType>(options_[kScene].index);
        taskBusy_ = true;
        log(std::string("Kalite testi başlıyor (sahne: ") + toString(scene) + ", 960x540)...");
        task_ = std::thread([this, s, scene]() {
            std::string err;
            auto fg = createAndInitialize(s, 960, 540, &err);
            if (!fg) {
                log("Kalite testi hatası: " + err);
            } else {
                ThreadPool pool;
                const QualityResult q = evaluateQuality(*fg, scene, s.multiplier, 4, &pool);
                char b[220];
                std::snprintf(b, sizeof(b), "  GarlyFG PSNR %.2f dB SSIM %.4f | karışım %.2f dB | kopya %.2f dB | kesme %d/%d",
                              q.psnrFG, q.ssimFG, q.psnrBlend, q.psnrDup, q.sceneCutsDetected, q.pairs);
                log(b);
                log(q.psnrFG > q.psnrBlend ? "  Sonuç: GarlyFG naif karışımdan daha iyi." : "  Sonuç: DİKKAT - karışımdan iyi değil.");
            }
            taskBusy_ = false;
        });
    }

    // --- drawing --------------------------------------------------------------

    void drawTitle(Canvas& c, int W) {
        c.fill(0, 0, W, 1, theme::kTitleBg);
        int x = c.text(1, 0, "◆ GarlyFG", Color{255, 255, 255}, true) + 2;
        c.text(x, 0, "v" GARLYFG_VERSION_STRING "  ·  Evrensel Frame Generation  ·  Multi Frame Gen 2x-4x",
               Color{210, 245, 240});
        const bool run = demo_.running() || liveRunning();
        std::string status = taskBusy_ ? "◌ TEST ÇALIŞIYOR " : (run ? (paused_ ? "❚❚ DURAKLATILDI " : "● ÇALIŞIYOR ") : "○ BEKLEMEDE ");
        if (liveRunning()) status = "● OYUN MODU ";
        c.text(W - textWidth(status) - 1, 0, status, run ? Color{180, 255, 190} : Color{230, 230, 230}, true);
    }

    void drawSettings(Canvas& c, int x, int y, int w, int h) {
        c.box(x, y, w, h, theme::kBorder, theme::kPanel, advanced_ ? "Ayarlar · gelişmiş" : "Ayarlar");
        for (int i = 0; i < visibleOptCount(); ++i) {
            const int yy = y + 1 + i;
            const bool sel = i == selected_;
            if (sel) c.fill(x + 1, yy, w - 2, 1, theme::kSelBg);
            c.text(x + 2, yy, sel ? "▸" : " ", theme::kAccent, true);
            c.text(x + 4, yy, options_[i].label, sel ? theme::kText : theme::kDim, sel);
            const std::string& v = options_[i].values[options_[i].index];
            const int vx = x + 18;
            c.text(vx, yy, "◂", sel ? theme::kAccent : theme::kBorder);
            c.text(vx + 2, yy, v, sel ? theme::kAccent : theme::kText, sel, w - 23);
            c.text(x + w - 3, yy, "▸", sel ? theme::kAccent : theme::kBorder);
        }
        if (advanced_) {
            const DemoConfig cfg = currentConfig();
            const double outFps = cfg.baseFps * cfg.settings.multiplier;
            c.text(x + 2, y + h - 2, "Demo hedefi: " + fmt("%.0f", cfg.baseFps) + " → " + fmt("%.0f", outFps) + " FPS",
                   theme::kAccent2, true);
        } else {
            c.text(x + 2, y + h - 2, "A: gelişmiş ayarlar (demo, test)", theme::kDim);
        }
    }

    void drawAdapters(Canvas& c, int x, int y, int w, int h) {
        if (h < 3) return;
        c.box(x, y, w, h, theme::kBorder, theme::kPanel, "Ekran Kartları");
        int yy = y + 1;
        if (adapters_.empty()) {
            c.text(x + 2, yy, "DXGI adaptörü yok (CPU kullanılır)", theme::kDim);
            return;
        }
        for (const auto& a : adapters_) {
            if (yy + 1 >= y + h - 1) break;
            c.text(x + 2, yy, "#" + std::to_string(a.index) + " " + a.name, theme::kText, true, w - 4);
            const std::string info = "  " + a.vendorName + " · " + formatBytes(a.dedicatedVideoMemory) + " · FL " +
                                     (a.maxFeatureLevel.empty() ? "?" : a.maxFeatureLevel);
            const int n = c.text(x + 2, yy + 1, info, theme::kDim, false, w - 8);
            c.text(x + 3 + n, yy + 1, a.computeCapable ? "✓" : "✗", a.computeCapable ? theme::kGood : theme::kBad, true);
            yy += 2;
        }
    }

    void drawPreview(Canvas& c, int x, int y, int w, int h) {
        c.box(x, y, w, h, demo_.running() ? theme::kBorderHi : theme::kBorder, theme::kPanel, "Önizleme");
        const int innerW = w - 4, innerRows = h - 3;
        const DemoConfig cfg = demo_.running() ? demo_.config() : currentConfig();
        // Fit the demo aspect ratio into the half-block pixel grid (1 cell = 1x2 px).
        int imgW = innerW;
        int imgH = imgW * cfg.height / std::max(1, cfg.width);
        if (imgH > innerRows * 2) {
            imgH = innerRows * 2;
            imgW = imgH * cfg.width / std::max(1, cfg.height);
        }
        imgH &= ~1;
        previewW_ = std::max(8, imgW);
        previewH_ = std::max(8, imgH);
        demo_.setPreviewSize(previewW_, previewH_);

        const int ix = x + 2 + (innerW - imgW) / 2;
        const int iy = y + 2;
        if (!demo_.running() || current_.image.empty()) {
#if defined(GARLYFG_HAS_LIVE)
            const char* msg = demo_.running() ? "Kareler hazırlanıyor..." : "D: sentetik demo (test sahnesi)";
#else
            const char* msg = demo_.running() ? "Kareler hazırlanıyor..." : "Enter: sentetik demo (test sahnesi)";
#endif
            c.text(x + (w - textWidth(msg)) / 2, y + h / 2, msg, theme::kDim);
#if defined(GARLYFG_HAS_LIVE)
            if (!demo_.running()) {
                const char* game = "Enter: OYUN MODU  ·  oyundayken Ctrl+Alt+G";
                c.text(x + (w - textWidth(game)) / 2, y + h / 2 - 2, game, theme::kAccent, true);
            }
#endif
            return;
        }
        if (current_.image.width == previewW_ && current_.image.height == previewH_) c.image(ix, iy, current_.image);
        else c.image(ix, iy, resizeBox(current_.image, previewW_, previewH_));

        std::string tag;
        Color tagBg;
        if (current_.generated) {
            tag = " ÜRETİLMİŞ KARE " + std::to_string(current_.subIndex) + "/" + std::to_string(current_.multiplier) + " ";
            tagBg = Color{200, 120, 0};
        } else {
            tag = " GERÇEK KARE #" + std::to_string(current_.realIndex) + " ";
            tagBg = Color{30, 140, 70};
        }
        c.textBg(x + 2, y + 1, tag, Color{255, 255, 255}, tagBg, true);
        const std::string q = "kuyruk " + std::to_string(demo_.queued()) + (slowmoFactor() > 1 ? "  ·  ağır çekim " + options_[kSlowmo].values[options_[kSlowmo].index] : "");
        c.text(x + w - textWidth(q) - 2, y + 1, q, theme::kDim);
    }

    void drawStats(Canvas& c, int x, int y, int w, int h) {
        c.box(x, y, w, h, theme::kBorder, theme::kPanel, "Canlı Performans");
        const DemoStats st = demo_.stats();
        const int lx = x + 2, vx = x + 17;
        int yy = y + 1;
        auto row = [&](const char* label, const std::string& value, Color col = theme::kText) {
            if (yy >= y + h - 1) return;
            c.text(lx, yy, label, theme::kDim);
            c.text(vx, yy, value, col, false, w - 19);
            ++yy;
        };
        const DemoConfig cfg = demo_.running() ? demo_.config() : currentConfig();
        const double budget = 1000.0 / cfg.baseFps;
        row("Backend", st.backendName.empty() ? "-" : st.backendName, theme::kAccent);
        row("Cihaz", st.deviceName.empty() ? "-" : st.deviceName);
        row("Hedef", fmt("%.0f", cfg.baseFps) + " → " + fmt("%.0f", cfg.baseFps * cfg.settings.multiplier) + " FPS (" +
                         std::to_string(cfg.settings.multiplier) + "x)");
        const char* unit = st.gpuTimes ? " ms (GPU)" : " ms";
        row("Hareket", fmt("%.2f", st.motionMs) + unit);
        row("Ara kare", fmt("%.2f", st.genMsPerFrame) + unit + " / kare");
        row("İş yükü", fmt("%.2f", st.gpuWorkMs) + " ms / gerçek kare");
        row("Toplam", fmt("%.2f", st.submitMs) + " ms (okuma dahil " + fmt("%.2f", st.readbackMs) + ")");
        if (yy < y + h - 1) {
            c.text(lx, yy, "Bütçe", theme::kDim);
            const float frac = static_cast<float>(st.submitMs / budget);
            const int gw = std::max(8, w - 32);
            c.gauge(vx, yy, gw, frac, frac < 0.8f ? theme::kGood : (frac < 1.0f ? theme::kAccent2 : theme::kBad), theme::kBorder);
            c.text(vx + gw + 1, yy, fmt("%.0f%%", frac * 100.0) + " / " + fmt("%.1f", budget) + " ms",
                   frac < 1.0f ? theme::kGood : theme::kBad);
            ++yy;
        }
        row("Efektif FPS", demo_.running() ? fmt("%.1f", effectiveFps_) + "  (gösterilen " + std::to_string(shown_) + ")" : "-",
            theme::kAccent2);
        row("Sahne", "kesme " + std::to_string(st.sceneCuts) + " · tutarsız blok " + fmt("%.0f%%", st.inconsistent * 100.0) +
                         " · maliyet " + fmt("%.3f", st.meanCost));
        if (yy < y + h - 1) {
            c.text(lx, yy, "Süre geçmişi", theme::kDim);
            std::vector<float> hist(history_.begin(), history_.end());
            c.sparkline(vx, yy, w - 19, hist, static_cast<float>(budget), theme::kAccent);
        }
    }

    void drawLog(Canvas& c, int x, int y, int w, int h) {
        c.box(x, y, w, h, theme::kBorder, theme::kPanel, "Günlük");
        std::lock_guard<std::mutex> lk(logMutex_);
        const int lines = h - 2;
        const int start = std::max(0, static_cast<int>(logs_.size()) - lines);
        for (int i = 0; i < lines && start + i < static_cast<int>(logs_.size()); ++i) {
            const std::string& s = logs_[start + i];
            const bool err = s.rfind("HATA", 0) == 0 || s.find("hatası") != std::string::npos;
            c.text(x + 2, y + 1 + i, s, err ? theme::kBad : theme::kText, false, w - 4);
        }
    }

#if defined(GARLYFG_HAS_LIVE)
    // First-run setup hints (Phase 18): what to check once for the best result.
    void drawWizard(Canvas& c, int x, int y, int w, int h) {
        c.box(x, y, w, h, theme::kBorder, theme::kPanel, "Kurulum önerileri (herhangi bir tuş: kapat · Y: tekrar aç)");
        int yy = y + 1;
        auto line = [&](const std::string& t, Color col, bool bold = false) {
            if (yy < y + h - 1) c.text(x + 2, yy, t, col, bold, w - 4);
            ++yy;
        };
        line("Ekran kartı: " + (hints_.displayGpu.empty() ? std::string("?") : hints_.displayGpu) +
                 fmt(" · ekran %.0f Hz", hints_.refreshHz) + (hints_.hdr ? " · HDR açık" : ""),
             theme::kAccent, true);
        ++yy;
        if (hints_.nvidia) {
            line("1) NVIDIA Denetim Masası → 3B ayarlarını yönet → 'Arka Plan Uygulaması Maks. Kare Hızı' = Kapalı.", theme::kText);
            line("   Açıksa GarlyFG'nin overlay'i oyun öndeyken o değere kısılır.", theme::kDim);
        } else {
            line("1) Sürücünüzde arka plan uygulamalarına kare hızı sınırı varsa kapatın.", theme::kText);
        }
        line(std::string("2) Donanım hızlandırmalı GPU zamanlama (HAGS): ") +
                 (hints_.hags < 0 ? "bilinmiyor" : (hints_.hags ? "açık ✓" : "kapalı — Ayarlar → Ekran → Grafik'ten açın")),
             hints_.hags == 0 ? theme::kAccent2 : theme::kText);
        if (hints_.refreshHz > 1) {
            const double r = hints_.refreshHz;
            line("3) Oyunda kare hızı sınırı koyun ve V-Sync'i kapatın: 2x için " + fmt("%.0f", r / 2) + ", 3x için " +
                     fmt("%.0f", r / 3) + ", 4x için " + fmt("%.0f", r / 4) + " FPS;",
                 theme::kText);
            line("   'Ekrana uyarla' çarpanında sınır şart değil ama sabit bir FPS daha akıcıdır.", theme::kDim);
        }
        line("4) Oyunu pencereli veya kenarlıksız tam ekran çalıştırın (özel tam ekran yakalanamaz).", theme::kText);
        line("5) Oyun modunda T: bu oyun için otomatik başlatma (oyun öne gelince GarlyFG başlar).", theme::kText);
        line("   Her oyunun ayarları ayrı profil olarak saklanır (%APPDATA%\\GarlyFG\\profiller).", theme::kDim);
    }
#endif

    void drawHelp(Canvas& c, int y, int W) {
        c.fill(0, y, W, 1, theme::kPanel);
        int x = 1;
        auto key = [&](const char* k, const char* d) {
            x += c.textBg(x, y, std::string(" ") + k + " ", Color{10, 10, 10}, theme::kAccent, true);
            x += c.text(x, y, std::string(" ") + d + "  ", theme::kDim);
        };
        key("↑↓", "seç");
        key("←→", "değiştir");
#if defined(GARLYFG_HAS_LIVE)
        if (liveRunning()) {
            key("O", "OYUN MODUNU DURDUR");
            key("T", autoStart_ ? "oto başlatma: açık" : "oto başlatma: kapalı");
        } else {
            key("Enter", "OYUN MODU");
        }
        key("Y", "öneriler");
        key("Ctrl+Alt+G", "oyunda aç/kapat");
        key("A", advanced_ ? "basit" : "gelişmiş");
        if (advanced_) {
            key("D", "demo");
            key("F", "FPS sayacı");
        }
#else
        key("Enter", "demo");
#endif
        if (advanced_) {
            key("B", "benchmark");
            key("K", "kalite");
            key("S", "ağır çekim");
            key("P", "duraklat");
        }
        key("Q", "çıkış");
    }

#if defined(GARLYFG_HAS_LIVE)
    void drawPicker(Canvas& c, int x, int y, int w, int h) {
        c.box(x, y, w, h, theme::kBorderHi, theme::kPanel, "Oyun Modu · Pencere Seç");
        c.text(x + 2, y + 1, "Frame Gen uygulanacak oyun penceresini seçin (pencereli / kenarlıksız tam ekran).",
               theme::kDim, false, w - 4);
        const int listTop = y + 3, rows = h - 5;
        if (windows_.empty()) {
            c.text(x + 2, listTop, "Yakalanabilir pencere bulunamadı. R ile yenileyin.", theme::kBad);
            return;
        }
        const int first = std::clamp(pickSel_ - rows / 2, 0, std::max(0, static_cast<int>(windows_.size()) - rows));
        for (int i = 0; i < rows && first + i < static_cast<int>(windows_.size()); ++i) {
            const auto& win = windows_[first + i];
            const int yy = listTop + i;
            const bool sel = first + i == pickSel_;
            if (sel) c.fill(x + 1, yy, w - 2, 1, theme::kSelBg);
            c.text(x + 2, yy, sel ? "▸" : " ", theme::kAccent, true);
            const std::string size = std::to_string(win.width) + "x" + std::to_string(win.height);
            const int titleW = std::max(10, w - 40);
            c.text(x + 4, yy, win.title, sel ? theme::kAccent : theme::kText, sel, titleW);
            c.text(x + 5 + titleW, yy, win.process, theme::kDim, false, 22);
            c.text(x + w - 2 - textWidth(size), yy, size, theme::kDim);
        }
        c.text(x + 2, y + h - 2, "↑↓ seç · Enter başlat · R yenile · Esc kapat", theme::kAccent2);
    }

    void drawLive(Canvas& c, int x, int y, int w, int h) {
        const LiveStats s = live_.stats();
        c.box(x, y, w, h, theme::kBorderHi, theme::kPanel, "Oyun Modu");
        int yy = y + 2;
        auto line = [&](const std::string& t, Color col, bool bold = false) {
            if (yy < y + h - 1) c.text(x + 3, yy, t, col, bold, w - 6);
            ++yy;
        };
        line("Hedef pencere : " + (s.target.empty() ? liveTitle_ : s.target), theme::kText, true);
        line("Durum         : " + s.status, s.overlayVisible ? theme::kGood : theme::kAccent2, true);
        line("Yakalama      : " + std::to_string(s.width) + "x" + std::to_string(s.height) + " · " + s.device, theme::kText);
        ++yy;
        const double target = s.targetFps > 0 ? std::min(s.targetFps, s.captureFps * 8.0) : s.captureFps * multiplier();
        line(fmt("Gerçek  %6.1f FPS", s.captureFps) + "   →   " + fmt("Çıkış  %6.1f FPS", s.outputFps) +
                 fmt("   (hedef %.0f", target) + fmt(", ekran %.0f Hz)", s.refreshHz),
             theme::kAccent, true);
        if (yy < y + h - 1 && target > 0) {
            const int gw = std::max(10, w - 26);
            const float frac = static_cast<float>(s.outputFps / target);
            c.text(x + 3, yy, "Hedefe ulaşma", theme::kDim);
            c.gauge(x + 18, yy, gw, frac, frac > 0.9f ? theme::kGood : theme::kBad, theme::kBorder);
            ++yy;
        }
        ++yy;
        if (!s.warning.empty()) line("⚠ " + s.warning, theme::kBad, true);
        line("Overlay yalnızca oyun penceresi öndeyken görünür ve tıklamaları oyuna geçirir.", theme::kDim);
        line("Oyun pencereli veya kenarlıksız tam ekran olmalı (özel tam ekran yakalanamaz).", theme::kDim);
        line("O: oyun modunu durdur · F: overlay FPS sayacı · ayar değişiklikleri anında uygulanır.", theme::kDim);
        line("Not: oyun içi sayaçlar (RTSS/Afterburner) sadece oyunun FPS'ini görür; GarlyFG çıkışını overlay'deki", theme::kDim);
        line("yeşil sayaç ve bu panel gösterir.", theme::kDim);
        if (s.captureApi == "DXGI")
            line("DXGI yakalama: overlay ekran yakalamadan hariç; OBS vb. üretilen kareleri kaydedemez (kayıt için WGC).",
                 theme::kAccent2);
    }

    void drawLiveStats(Canvas& c, int x, int y, int w, int h) {
        c.box(x, y, w, h, theme::kBorder, theme::kPanel, "Canlı Performans · Oyun Modu");
        const LiveStats s = live_.stats();
        const int lx = x + 2, vx = x + 17;
        int yy = y + 1;
        auto row = [&](const char* label, const std::string& value, Color col = theme::kText) {
            if (yy >= y + h - 1) return;
            c.text(lx, yy, label, theme::kDim);
            c.text(vx, yy, value, col, false, w - 19);
            ++yy;
        };
        const double ratio = s.ratio > 0 ? s.ratio : multiplier();
        row("Cihaz", s.device.empty() ? "-" : s.device, theme::kAccent);
        if (s.recoveries > 0)
            row("Kurtarma", std::to_string(s.recoveries) + " kez yeniden kuruldu (son: " + s.lastRecovery + ")", theme::kAccent2);
        if (s.crossAdapter) row("Ekran GPU'su", s.displayGpu + " (çift GPU: kopya Windows'ta)", theme::kAccent2);
        row("Kare oranı", fmt("%.2fx", ratio) + (s.targetFps > 0 ? fmt(" (hedef %.0f FPS, kesirli)", s.targetFps) : " (sabit)"));
        row("Hareket", fmt("%.2f ms (GPU)", s.motionMs));
        row("Ara kare", fmt("%.2f ms (GPU) / kare", s.interpMs));
        row("İş yükü", fmt("%.2f ms / gerçek kare", s.motionMs + s.interpMs * std::max(0.0, ratio - 1.0)));
        row("Present", fmt("%.2f ms", s.presentMs), s.presentMs > 10 ? theme::kBad : theme::kText);
        row("Akış ölçeği", std::string(flowLevelName(s.flowLevel)) + (s.autoFlow ? " (otomatik)" : ""));
        row("Yakalama", (s.captureApi.empty() ? std::string("-") : s.captureApi) + (s.hdr ? " · HDR (scRGB)" : "") +
                            (s.hags < 0 ? "" : (s.hags ? " · HAGS açık" : " · HAGS kapalı")));
        row("Vblank kilidi", s.vblankLocked ? "açık (" + std::to_string(s.displayDrops) + " çakışan kare atlandı)" : "kapalı");
        row("GPU önceliği", s.gpuPriority > 0 ? "+" + std::to_string(s.gpuPriority) + " (yükseltildi)" : "varsayılan",
            s.gpuPriority > 0 ? theme::kGood : theme::kDim);
        row("Gecikme", fmt("%.1f ms (gerçek kare → sunum)", s.latencyMs) +
                           (s.displayLatencyMs > 0 ? fmt(" · %.1f ms ekrana çıkış", s.displayLatencyMs) : std::string()));
        row("Kareler", std::to_string(s.realFrames) + " gerçek · " + std::to_string(s.generatedFrames) + " üretilmiş · " +
                           std::to_string(s.droppedCaptures) + " atlanan");
        row("Sahne", "kesme " + std::to_string(s.sceneCuts) + (s.sceneChange ? " · şu an kesme" : ""));
        if (yy < y + h - 1 && s.captureFps > 0) {
            const double budget = 1000.0 / s.captureFps;
            c.text(lx, yy, "Bütçe", theme::kDim);
            const float frac = static_cast<float>((s.motionMs + s.interpMs * std::max(0.0, ratio - 1.0)) / budget);
            const int gw = std::max(8, w - 32);
            c.gauge(vx, yy, gw, frac, frac < 0.8f ? theme::kGood : (frac < 1.0f ? theme::kAccent2 : theme::kBad), theme::kBorder);
            c.text(vx + gw + 1, yy, fmt("%.0f%%", frac * 100.0) + " / " + fmt("%.1f", budget) + " ms", theme::kDim);
            ++yy;
        }
        if (yy < y + h - 1) {
            c.text(lx, yy, "Süre geçmişi", theme::kDim);
            std::vector<float> hist(liveHistory_.begin(), liveHistory_.end());
            c.sparkline(vx, yy, w - 19, hist, s.captureFps > 0 ? static_cast<float>(1000.0 / s.captureFps) : 33.3f,
                        theme::kAccent);
        }
    }

    LiveSession live_;
    HotkeyListener hotkeys_;
    bool picker_ = false;
    std::vector<CaptureWindowInfo> windows_;
    int pickSel_ = 0;
    uintptr_t liveHwnd_ = 0;
    std::string liveTitle_;
    // Phase 18
    std::string liveProcess_;   // exe of the game in live mode (profile name)
    bool autoStart_ = false;    // profile option of liveProcess_
    std::string autoSuppress_;  // stopped by the user: no auto start while it stays in front
    double lastAutoScan_ = 0.0;
    bool wizard_ = false;
    SystemHints hints_;
    std::string lastLiveError_, lastLiveWarning_;
    uint64_t lastLiveReal_ = 0;
    std::deque<float> liveHistory_;

public:
    // --ui-test helpers
    void testOpenPicker() { openPicker(); }
    void testClosePicker() { picker_ = false; }
    void testWizard(bool on) {
        hints_ = querySystemHints();
        wizard_ = on;
    }

private:
#endif

    std::vector<AdapterInfo> adapters_;
    std::vector<Option> options_;
    FGSettings baseSettings_;
    int selected_ = 0;
    bool advanced_ = false;
    bool quit_ = false;
    bool paused_ = false;

    DemoRunner demo_;
    PreviewFrame current_;
    int previewW_ = 64, previewH_ = 36;
    double nextShow_ = 0;
    int shown_ = 0;
    int underflows_ = 0;
    double fpsWindowStart_ = 0;
    int fpsWindowFrames_ = 0;
    double effectiveFps_ = 0;
    int lastReal_ = -1;
    std::deque<float> history_;
    std::string lastError_;

    std::thread task_;
    std::atomic<bool> taskBusy_{false};

    std::mutex logMutex_;
    std::deque<std::string> logs_;
    std::FILE* logFile_ = nullptr;
    double logStart_ = nowSeconds();
};

int runUiTest(const CliOptions& cli) {
    App app(cli);
    Canvas canvas;
    canvas.resize(140, 45);
    app.draw(canvas);  // computes preview size
    app.startDemo();
    const double start = nowSeconds();
    while (nowSeconds() - start < 2.0) {
        app.tick(nowSeconds());
        app.draw(canvas);
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    app.draw(canvas);
    std::cout << canvas.plainText();
    const DemoStats st = app.demo().stats();
    app.demo().stop();
    std::cout << "ui-test: " << st.realFrames << " gerçek kare işlendi, backend " << st.backendName << "\n";
#if defined(GARLYFG_HAS_LIVE)
    app.testOpenPicker();
    app.draw(canvas);
    std::cout << "\n--- oyun modu pencere seçici ---\n" << canvas.plainText();
    app.testClosePicker();
    app.testWizard(true);
    app.draw(canvas);
    std::cout << "\n--- kurulum önerileri ---\n" << canvas.plainText();
    app.testWizard(false);
    // If fg_testwindow is open, also exercise the live (game mode) screens.
    const CaptureWindowInfo tw = findCaptureWindow("GarlyFG Test");
    if (tw.hwnd) {
        app.startLive(tw.hwnd, tw.title);
        const double t0 = nowSeconds();
        while (nowSeconds() - t0 < 3.0) {
            app.tick(nowSeconds());
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        app.draw(canvas);
        std::cout << "\n--- oyun modu ---\n" << canvas.plainText();
        app.stopLive();
    }
#endif
    return st.realFrames > 1 && st.error.empty() ? 0 : 1;
}

int runInteractive(const CliOptions& cli) {
    Terminal term;
    if (!term.open()) {
        std::cerr << "Terminal açılamadı (konsol değil?). --headless veya --help kullanın.\n";
        return 1;
    }
    App app(cli, !cli.anyArgs);  // plain `garlyfg` restores the saved settings
    Canvas front, back;
    int lastW = 0, lastH = 0;
    while (!app.quit()) {
        KeyEvent ev;
        bool resized = false;
        while (term.poll(ev)) {
            if (ev.key == Key::Resize) resized = true;
            else app.handleKey(ev);
        }
        int cols = 0, rows = 0;
        term.size(cols, rows);
        cols = std::max(cols - 1, 20);  // keep the last column free: avoids auto-wrap scrolling
        rows = std::max(rows, 10);
        const bool full = resized || cols != lastW || rows != lastH;
        if (full) {
            lastW = cols;
            lastH = rows;
            front.resize(cols, rows);
            back.resize(0, 0);
        }
        app.tick(nowSeconds());
        if (cols < 90 || rows < 28) {
            front.clear(theme::kBg);
            front.text(1, 1, "Pencere çok küçük: en az 90x28 gerekli (" + std::to_string(cols) + "x" +
                                 std::to_string(rows) + ")", theme::kBad, true);
            front.text(1, 3, "Q: çıkış", theme::kDim);
        } else {
            app.draw(front);
        }
        term.write(front.render(full ? nullptr : &back));
        back = front;
        std::this_thread::sleep_for(std::chrono::milliseconds(8));
    }
    term.close();
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
#if defined(_WIN32)
    SetConsoleOutputCP(CP_UTF8);
    // Physical pixel coordinates for window capture / overlay placement.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
#endif
    CliOptions cli;
    std::string err;
    if (!parseCli(argc, argv, cli, err)) {
        std::cerr << "HATA: " << err << "\n\n";
        printHelp();
        return 2;
    }
    if (cli.help) {
        printHelp();
        return 0;
    }
    diag::installCrashHandler();
    if (cli.diag) {
        const std::string path = diag::writeReport();
        std::printf(path.empty() ? "HATA: tanı raporu yazılamadı\n" : "Tanı raporu: %s\n", path.c_str());
        return path.empty() ? 1 : 0;
    }
    if (cli.crashTest) {
        volatile int* p = nullptr;
        *p = 42;  // deliberate access violation: the crash handler must write a minidump
    }
#if defined(GARLYFG_HAS_LIVE)
    if (cli.listWindows) return runListWindows();
    if (!cli.capture.empty()) return runCapture(cli);
#endif
    if (cli.headless) return runHeadless(cli);
    if (cli.uiTest) return runUiTest(cli);
    return runInteractive(cli);
}

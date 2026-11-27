// GarlyFG - terminal UI application.
//
//   garlyfg                 interactive TUI (live demo, benchmark, quality test)
//   garlyfg --headless      run the pipeline without UI and print statistics
//   garlyfg --ui-test       render the UI for ~2 s off-screen and dump it as text
//   garlyfg --help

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

std::string formatBytes(uint64_t b) {
    if (b >= (1ull << 30)) return fmt("%.1f GB", static_cast<double>(b) / (1ull << 30));
    return fmt("%.0f MB", static_cast<double>(b) / (1ull << 20));
}

struct CliOptions {
    bool help = false;
    bool headless = false;
    bool uiTest = false;
    int frames = 120;
    FGSettings settings;
    SceneType scene = SceneType::Objects;
    double fps = 30.0;
    int width = 1280, height = 720;
};

bool parseCli(int argc, char** argv, CliOptions& o, std::string& err) {
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) { err = a + " bir değer bekliyor"; return {}; }
            return argv[++i];
        };
        if (a == "-h" || a == "--help") o.help = true;
        else if (a == "--headless") o.headless = true;
        else if (a == "--ui-test") o.uiTest = true;
        else if (a == "--frames") o.frames = std::atoi(next().c_str());
        else if (a == "-m" || a == "--multiplier") o.settings.multiplier = std::atoi(next().c_str());
        else if (a == "-b" || a == "--backend") { if (!parseBackend(next(), o.settings.backend)) err = "geçersiz backend"; }
        else if (a == "-q" || a == "--quality") { if (!parseQuality(next(), o.settings.quality)) err = "geçersiz kalite"; }
        else if (a == "--scene") { if (!parseScene(next(), o.scene)) err = "geçersiz sahne"; }
        else if (a == "--fps") o.fps = std::atof(next().c_str());
        else if (a == "--adapter") {
            const std::string v = next();
            o.settings.adapterIndex = (v == "warp") ? kAdapterWarp : std::atoi(v.c_str());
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
        "  --ui-test                arayüzü ekransız ~2 sn çalıştırıp metin olarak dök\n"
        "  --frames N               headless modda gerçek kare sayısı (varsayilan 120)\n"
        "  -b, --backend B          auto | cpu | d3d11\n"
        "  --adapter N|warp         GPU adaptör indeksi (fg_gpuinfo ile listele)\n"
        "  -m, --multiplier N       2 | 3 | 4\n"
        "  -q, --quality Q          performance | balanced | quality\n"
        "  --scene S                objects | pan | rotate | fast | scenecut\n"
        "  --fps F                  temel (gerçek) FPS, varsayilan 30\n"
        "  --res GENxYÜK            demo çözünürlüğü, varsayilan 1280x720\n\n"
        "Arayuz tuşları: Yukarı/Aşağı seç, Sol/Sağ değiştir, Enter başlat/durdur,\n"
        "                B benchmark, K kalite testi, S ağır çekim, P duraklat, Q çıkış\n";
}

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

enum Opt { kBackend, kAdapter, kMultiplier, kQuality, kScene, kFps, kRes, kSceneDetect, kSlowmo, kOptCount };

struct Option {
    const char* label;
    std::vector<std::string> values;
    int index = 0;
};

class App {
public:
    explicit App(const CliOptions& cli) {
        adapters_ = enumerateAdapters();
        buildOptions(cli);
        log("GarlyFG " GARLYFG_VERSION_STRING " hazır. Enter ile canlı demoyu başlat.");
        log(std::to_string(adapters_.size()) + " grafik adaptörü bulundu.");
    }
    ~App() {
        demo_.stop();
        if (task_.joinable()) task_.join();
    }

    bool quit() const { return quit_; }

    void handleKey(const KeyEvent& ev) {
        switch (ev.key) {
            case Key::Up: selected_ = (selected_ + kOptCount - 1) % kOptCount; break;
            case Key::Down:
            case Key::Tab: selected_ = (selected_ + 1) % kOptCount; break;
            case Key::Left: changeOption(selected_, -1); break;
            case Key::Right: changeOption(selected_, +1); break;
            case Key::Enter: toggleDemo(); break;
            case Key::Escape: quit_ = true; break;
            case Key::Char:
                switch (std::tolower(static_cast<unsigned char>(ev.ch))) {
                    case 'q': quit_ = true; break;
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
        const int setH = kOptCount + 4;
        drawSettings(c, 0, 1, leftW, setH);
        drawAdapters(c, 0, 1 + setH, leftW, mainH - setH);
        const int rx = leftW, rw = W - leftW;
        const int statsH = 13;
        const int prevH = std::max(6, mainH - statsH);
        drawPreview(c, rx, 1, rw, prevH);
        drawStats(c, rx, 1 + prevH, rw, mainH - prevH);
        drawLog(c, 0, 1 + mainH, W, logH);
        drawHelp(c, H - 1, W);
    }

    void log(const std::string& s) {
        std::lock_guard<std::mutex> lk(logMutex_);
        logs_.push_back(s);
        while (logs_.size() > 100) logs_.pop_front();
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

        options_[kAdapter] = {"GPU", {"Otomatik"}, 0};
        for (const auto& a : adapters_) options_[kAdapter].values.push_back("#" + std::to_string(a.index) + " " + a.name);
        options_[kAdapter].values.push_back("WARP (yazılım)");
        if (cli.settings.adapterIndex >= 0 && cli.settings.adapterIndex < static_cast<int>(adapters_.size()))
            options_[kAdapter].index = cli.settings.adapterIndex + 1;
        if (cli.settings.adapterIndex == kAdapterWarp)
            options_[kAdapter].index = static_cast<int>(options_[kAdapter].values.size()) - 1;

        options_[kMultiplier] = {"Çarpan", {"2x", "3x", "4x"}, cli.settings.multiplier - 2};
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
        options_[kSlowmo] = {"Ağır çekim", {"Yok", "2x yavaş", "4x yavaş", "8x yavaş"}, 0};
        baseSettings_ = cli.settings;
    }

    double slowmoFactor() const { return static_cast<double>(1 << options_[kSlowmo].index); }
    double baseFps() const { return std::atof(options_[kFps].values[options_[kFps].index].c_str()); }
    int multiplier() const { return options_[kMultiplier].index + 2; }

    FGSettings currentSettings() const {
        FGSettings s = baseSettings_;
        s.multiplier = multiplier();
        s.quality = static_cast<QualityPreset>(options_[kQuality].index);
        const int b = options_[kBackend].index;
        s.backend = b == 0 ? BackendType::Auto : (b == 1 ? BackendType::CPU : BackendType::D3D11);
        const int a = options_[kAdapter].index;
        const int nA = static_cast<int>(options_[kAdapter].values.size());
        s.adapterIndex = a == 0 ? kAdapterAuto : (a == nA - 1 ? kAdapterWarp : a - 1);
        s.sceneChangeDetection = options_[kSceneDetect].index == 0;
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
        if (opt != kSlowmo && demo_.running()) startDemo();  // apply immediately
    }

    void toggleDemo() {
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
        const bool run = demo_.running();
        const std::string status = taskBusy_ ? "◌ TEST ÇALIŞIYOR " : (run ? (paused_ ? "❚❚ DURAKLATILDI " : "● ÇALIŞIYOR ") : "○ BEKLEMEDE ");
        c.text(W - textWidth(status) - 1, 0, status, run ? Color{180, 255, 190} : Color{230, 230, 230}, true);
    }

    void drawSettings(Canvas& c, int x, int y, int w, int h) {
        c.box(x, y, w, h, theme::kBorder, theme::kPanel, "Ayarlar");
        for (int i = 0; i < kOptCount; ++i) {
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
        const DemoConfig cfg = currentConfig();
        const double outFps = cfg.baseFps * cfg.settings.multiplier;
        c.text(x + 2, y + h - 2, "Hedef: " + fmt("%.0f", cfg.baseFps) + " → " + fmt("%.0f", outFps) + " FPS", theme::kAccent2, true);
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
            const char* msg = demo_.running() ? "Kareler hazırlanıyor..." : "Canlı demoyu başlatmak için Enter";
            c.text(x + (w - textWidth(msg)) / 2, y + h / 2, msg, theme::kDim);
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

    void drawHelp(Canvas& c, int y, int W) {
        c.fill(0, y, W, 1, theme::kPanel);
        int x = 1;
        auto key = [&](const char* k, const char* d) {
            x += c.textBg(x, y, std::string(" ") + k + " ", Color{10, 10, 10}, theme::kAccent, true);
            x += c.text(x, y, std::string(" ") + d + "  ", theme::kDim);
        };
        key("↑↓", "seç");
        key("←→", "değiştir");
        key("Enter", "başlat/durdur");
        key("B", "benchmark");
        key("K", "kalite");
        key("S", "ağır çekim");
        key("P", "duraklat");
        key("Q", "çıkış");
    }

    std::vector<AdapterInfo> adapters_;
    std::vector<Option> options_;
    FGSettings baseSettings_;
    int selected_ = 0;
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
    return st.realFrames > 1 && st.error.empty() ? 0 : 1;
}

int runInteractive(const CliOptions& cli) {
    Terminal term;
    if (!term.open()) {
        std::cerr << "Terminal açılamadı (konsol değil?). --headless veya --help kullanın.\n";
        return 1;
    }
    App app(cli);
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
    if (cli.headless) return runHeadless(cli);
    if (cli.uiTest) return runUiTest(cli);
    return runInteractive(cli);
}

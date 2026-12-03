#include "app.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <iostream>

namespace gfg::app {

bool parseCli(int argc, char** argv, CliOptions& o, std::string& err) {
    o.anyArgs = argc > 1;
    // Load defaults through the same schema used by GUI profiles; explicit CLI flags below override them.
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::string(argv[i]) != "--config") continue;
        o.configFile = argv[i + 1];
        AppSettings state;
        if (!readSettingsState(o.configFile, state)) {
            err = "yapılandırma okunamadı: " + o.configFile;
            return false;
        }
        applySettingsToCli(state, o);
        break;
    }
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
                o.targetFps = 0.0;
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
        } else if (a == "--config") {
            o.configFile = next();  // already loaded before applying explicit overrides
        } else if (a == "--capture") {
            o.capture = next();
        } else if (a == "--list-windows") {
            o.listWindows = true;
        } else if (a == "--max-ratio") {
            o.maxRatio = std::clamp(std::atof(next().c_str()), 1.0, 8.0);
        } else if (a == "--measure-fps") {
            o.measureFps = next();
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
        } else if (a == "--counter-pos") {
            const std::string v = next();
            if (v == "tl") o.counterCorner = 0;
            else if (v == "tr") o.counterCorner = 1;
            else if (v == "bl") o.counterCorner = 2;
            else if (v == "br") o.counterCorner = 3;
            else err = "--counter-pos tl|tr|bl|br bekliyor";
        } else if (a == "--counter-scale") {
            const double v = std::atof(next().c_str());
            if (v >= 0.5 && v <= 3.0) o.counterScale = v;
            else err = "--counter-scale 0.5..3 bekliyor";
        } else if (a == "--counter-detail") {
            const std::string v = next();
            if (v == "on") o.counterDetail = true;
            else if (v == "off") o.counterDetail = false;
            else err = "--counter-detail on|off bekliyor";
        } else if (a == "--power-saver") {
            const std::string v = next();
            if (v == "on") o.powerSaver = true;
            else if (v == "off") o.powerSaver = false;
            else err = "--power-saver on|off bekliyor";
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
            else if (v == "auto" || v == "otomatik") o.latency = LatencyMode::Auto;
            else err = "--latency auto|low|balanced|smooth|ultra bekliyor";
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

const char* helpText() {
    return
        "GarlyFG " GARLYFG_VERSION_STRING " - her ekran kartında çalışan Frame Generation (2x-4x)\n\n"
        "Kullanım: garlyfg [seçenekler]\n"
        "  (seçenek yok)            pencereli arayüz (yalnız ayar seçenekleriyle de açılır)\n"
        "  -h, --help               bu yardım\n"
        "  --headless               arayüzsüz çalıştır, istatistikleri yazdır\n"
        "  --diag                   tanı raporu yaz (sürüm, GPU, HAGS/HDR, ayarlar, profiller, log, çökme dökümleri)\n"
        "  --ui-test                arayüzü ekransız ~2 sn çalıştır, her sayfanın PNG görüntüsünü %TEMP%\\garlyfg_ui'ye yaz\n"
        "  --frames N               headless modda gerçek kare sayısı (varsayılan 120)\n"
        "  --config DOSYA           surum=2 ayarlarını yükle; sonra verilen CLI seçenekleri dosyayı geçersiz kılar\n"
        "  -b, --backend B          auto | cpu | d3d11\n"
        "  --adapter N|warp         GPU adaptör indeksi (fg_gpuinfo ile listele)\n"
        "  -m, --multiplier N       2 (varsayılan) | 3 | 4 | auto (oyun modu: ekran tazelemesine uyarla)\n"
        "  -q, --quality Q          performance | balanced | quality\n"
        "  --scene S                objects | pan | rotate | fast | scenecut\n"
        "  --fps F                  temel (gerçek) FPS, varsayılan 30\n"
        "  --res GENxYÜK            demo çözünürlüğü, varsayılan 1280x720\n\n"
        "Oyun modu (gerçek pencere yakalama + overlay, D3D11):\n"
        "  --list-windows           yakalanabilir pencereleri listele\n"
        "  --capture METİN          başlığı/işlem adı METİN içeren pencereye Frame Gen uygula\n"
        "  --measure-fps METİN      oyunun kendi FPS'ini ölç (Frame Gen yok; taban ölçümü), --seconds kadar\n"
        "  --seconds N              N saniye sonra dur (varsayılan: pencere kapanana kadar; --measure-fps: 10)\n"
        "  --no-counter             overlay'deki GarlyFG FPS sayacını gizle\n"
        "  --counter-pos P          tl (varsayılan) | tr | bl | br  sayacın köşesi\n"
        "  --counter-scale S        0.5..3 sayaç boyutu (varsayılan 1)\n"
        "  --counter-detail on|off  ikinci satır: gecikme (ms) ve çıkış/gerçek oranı\n"
        "  --latency M              auto (varsayılan) | low | balanced | smooth | ultra (tahmin: gerçek kare hemen, ara kareler\n"
        "                           ileri tahmin)\n"
        "  --flow F                 auto (varsayılan) | 100 | 50 | 25 | 12  akış ölçeği (%)\n"
        "  --target T               refresh | FPS  hedef FPS modu: kesirli çarpanla sabit çıkış (ör. 47 -> 200)\n"
        "  --max-ratio R            1..8 (varsayılan 8)  hedef FPS / ekrana uyarla: gerçek kare başına en çok R çıkış karesi\n"
        "  --vblank V               off (varsayılan) | on  ekran tazelemesine kilitli sunum (deneysel)\n"
        "  --sync-gpu               her aşamada GPU'yu bekle (ölçüm için; gecikmeyi artırır)\n"
        "  --capture-api A          auto (varsayılan, WGC) | wgc | dxgi  yakalama arka ucu (dxgi: overlay kayıt yazılımlarında da görünmez)\n"
        "  --hdr H                  auto (varsayılan: monitör HDR ise) | on | off  scRGB (FP16) yakalama ve sunum\n"
        "  --power-saver on|off     güç tasarrufu: tümleşik GPU'da Performans, daha erken akış düşürme, en çok 120 FPS\n"
        "  --neural on|off          deneysel nöral iyileştirme (küçük CNN, SDR, varsayılan kapalı)\n"
        "  --fallback F             off (varsayılan) | normal | high  hareketin güvenilmez olduğu yerde en yakın gerçek kareye yaklaş\n"
        "  --hud-protect on|off     sabit HUD / altyazı koruması (varsayılan açık)\n"
        "  --hud x,y,g,y            her zaman sabit tutulacak bölge, pencerenin yüzdesi (ör. mini harita 80,75,18,22; en fazla 4)\n"
        "  --always-show            oyun önde değilken de overlay'i göster (test için)\n\n"
        "Arayüz: Oyun Modu sayfasında pencereyi seçip OYUN MODUNU BAŞLAT; Ayarlar (FPS sayacı, kısayollar dahil),\n"
        "        Profiller, Telemetri, Sistem, Günlük.\n"
        "Kısayollar (yalnız pencereli arayüz açıkken; Ayarlar'dan değiştirilebilir): varsayılan Ctrl+Alt+G Frame Gen\n"
        "        aç/kapat, Ctrl+Alt+M çarpanı değiştir, Ctrl+Alt+H sayacı göster/gizle. --capture ile kısayol yoktur.\n"
        "garlyfg-cli.exe aynı programın konsol sürümüdür (betikler çıktıyı beklemek için onu kullanmalı).\n";
}

void printHelp() { std::cout << helpText(); }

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

}  // namespace gfg::app

#include "app.hpp"
#include "session_log.hpp"

#if defined(GARLYFG_HAS_LIVE)

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>
#include <vector>

namespace gfg::app {

int runListWindows() {
    const auto list = listCaptureWindows();
    std::printf("%zu yakalanabilir pencere:\n", list.size());
    for (const auto& w : list)
        std::printf("  %-48.48s  %-22.22s  %dx%d%s\n", w.title.c_str(), w.process.c_str(), w.width, w.height,
                    w.minimized ? "  (küçültülmüş)" : "");
    return 0;
}

// The game's own frame rate without GarlyFG (capture only): baseline for what frame generation costs the game.
int runMeasureFps(const CliOptions& o) {
    const CaptureWindowInfo win = findCaptureWindow(o.measureFps);
    if (!win.hwnd) {
        std::fprintf(stderr, "HATA: '%s' içeren pencere bulunamadı\n", o.measureFps.c_str());
        return 1;
    }
    std::vector<double> fps, gaps;
    std::string err;
    const double seconds = o.seconds > 0 ? o.seconds : 10.0;
    if (!measureWindowFps(win.hwnd, seconds, fps, &err, &gaps)) {
        std::fprintf(stderr, "HATA: %s\n", err.c_str());
        return 1;
    }
    double sum = 0;
    for (size_t i = 0; i < fps.size(); ++i) {
        std::printf("  [%3zus] oyun %5.1f FPS | en uzun kare aralığı %6.1f ms\n", i + 1, fps[i],
                    i < gaps.size() ? gaps[i] : 0.0);
        sum += fps[i];
    }
    std::printf("Ortalama: %.1f FPS (%zu sn, Frame Gen yok)\n", fps.empty() ? 0.0 : sum / fps.size(), fps.size());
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
    cfg.maxRatio = o.maxRatio;
    cfg.captureApi = o.captureApi;
    cfg.powerSaver = o.powerSaver;
    cfg.counter = counterStyleOf(o);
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
    const std::string settingsText = modeText + ", " + toString(o.settings.quality) + ", " +
                                     toString(o.settings.backend) + ", gecikme " + toString(o.latency) +
                                     ", akış " + flowLevelName(o.settings.flowLevel);
    SessionLog journal(win.title + " (" + win.process + ")", settingsText);
    journal.info("Yakalama ve overlay başlatıldı.");
    std::printf("Oyun modu: '%s' (%s, %dx%d) | %s | Ctrl+C ile dur\n", win.title.c_str(), win.process.c_str(),
                win.width, win.height, modeText.c_str());
    if (o.captureApi == 2)
        std::printf("Not: DXGI yakalamada overlay ekran yakalamadan hariç tutulur; OBS / Xbox Game Bar gibi kayıt "
                    "yazılımları üretilen kareleri göremez. Kayıt için --capture-api wgc kullanın.\n");
    SetConsoleCtrlHandler([](DWORD) -> BOOL { g_ctrlC = true; return TRUE; }, TRUE);
    const double start = nowSeconds();
    double sumCapture = 0, sumOutput = 0, sumLatency = 0, sumDisplayLatency = 0;
    int samples = 0;
    double peakVramMb = 0;
    std::vector<double> outputSamples;
    std::string lastWarning;
    while (live.running() && !g_ctrlC && (o.seconds <= 0 || nowSeconds() - start < o.seconds)) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        const LiveStats s = live.stats();
        // Hidden overlay (game not in front): nothing reaches the screen, so there is no output and no display latency.
        char display[32];
        if (s.overlayVisible || s.displayLatencyMs > 0.0) std::snprintf(display, sizeof(display), "ekran %5.1f", s.displayLatencyMs);
        else std::snprintf(display, sizeof(display), "ekran gizli");
        std::string flags = std::string(s.extrapolating ? " | tahmin" : "") + (s.fastMotion ? " | hızlı hareket: ara kare" : "") +
                            (s.halfRate ? " | yarım hız" : "");
        if (s.motionKnown) {
            char mv[32];
            std::snprintf(mv, sizeof(mv), " | hareket %%%.1f", s.motionPx);
            flags += mv;
        }
        std::printf("  [%5.1fs] gerçek %5.1f FPS -> çıkış %6.1f FPS | ekran %3.0f Hz | hareket %.2f ms | ara kare %.2f ms"
                    " | gecikme %5.1f ms (%s) | present %.2f ms | akış %s%s | oran %.2fx | düzensiz %d (en uzun %.1f ms) | VRAM %.0f MB | %s\n",
                    nowSeconds() - start, s.captureFps, s.outputFps, s.refreshHz, s.motionMs, s.interpMs, s.latencyMs,
                    display, s.presentMs, flowLevelName(s.flowLevel), flags.c_str(), s.ratio, s.uneven,
                    s.worstIntervalMs, s.vramMb, s.status.c_str());
        if (s.vblankLocked)
            std::printf("           tazeleme kilidi: periyot %.3f ms | atlanan ara kare %d\n", s.displayPeriodMs,
                        s.displayDrops);
        if (!s.warning.empty() && warningKind(s.warning) != warningKind(lastWarning)) {
            std::printf("  UYARI: %s\n", s.warning.c_str());
            journal.warning(s.warning);
        }
        lastWarning = s.warning;
        peakVramMb = std::max(peakVramMb, s.vramMb);
        std::fflush(stdout);
        if (s.captureFps > 0 && s.overlayVisible) {  // hidden seconds show nothing: not part of the averages
            sumCapture += s.captureFps;
            sumOutput += s.outputFps;
            sumLatency += s.latencyMs;
            sumDisplayLatency += s.displayLatencyMs;
            outputSamples.push_back(s.outputFps);
            ++samples;
        }
    }
    const LiveStats s = live.stats();
    if (!live.stop()) {
        const std::string msg = "oyun modu 3 saniyede durmadı (\"" + s.status + "\" adımında, " + live.stuckIn() +
                                " çağrısında takılı), arka planda bırakıldı";
        std::fprintf(stderr, "UYARI: %s\n", msg.c_str());
        journal.warning(msg);
        if (!live.stuckStack().empty()) {
            std::fprintf(stderr, "  çağrı yığını: %s\n", live.stuckStack().c_str());
            journal.warning("çağrı yığını: " + live.stuckStack());
        }
    }
    SessionSummary summary;
    summary.averageCaptureFps = samples ? sumCapture / samples : 0.0;
    summary.averageOutputFps = samples ? sumOutput / samples : 0.0;
    summary.averageLatencyMs = samples ? sumLatency / samples : 0.0;
    summary.averageDisplayLatencyMs = samples ? sumDisplayLatency / samples : 0.0;
    summary.p1OutputFps = percentile1(outputSamples);
    summary.realFrames = s.realFrames;
    summary.generatedFrames = s.generatedFrames;
    summary.droppedCaptures = s.droppedCaptures;
    summary.sceneCuts = s.sceneCuts;
    summary.recoveries = s.recoveries;
    summary.device = s.device;
    summary.captureApi = s.captureApi;
    summary.hdr = s.hdr;
    if (!s.error.empty()) journal.error(s.error);
    else journal.info("Oturum kullanıcı veya süre sınırıyla tamamlandı.");
    const std::string sessionPath = journal.write(summary);
    if (sessionPath.empty()) std::fprintf(stderr, "UYARI: yerel oturum özeti yazılamadı.\n");
    else std::printf("Yerel oturum özeti: %s\n", sessionPath.c_str());
    if (!s.error.empty()) {
        std::fprintf(stderr, "HATA: %s\n", s.error.c_str());
        return 1;
    }
    std::printf("\nÖzet: %llu gerçek, %llu üretilmiş kare | ort. gerçek %.1f FPS -> çıkış %.1f FPS | p1 %.1f FPS | "
                "gecikme %.1f ms | kurtarma %d\n",
                static_cast<unsigned long long>(s.realFrames), static_cast<unsigned long long>(s.generatedFrames),
                summary.averageCaptureFps, summary.averageOutputFps, summary.p1OutputFps,
                summary.averageLatencyMs, s.recoveries);
    std::printf("Yakalama yolu (%s%s): bekleme %.2f ms | aktarım %.3f ms (CPU) | kare yaşı %.2f ms (yakalama -> hazır) | "
                "present %.2f ms\n",
                s.captureApi.c_str(), s.hdr ? ", HDR" : "", s.acquireMs, s.pushMs, s.captureAgeMs, s.presentMs);
    if (peakVramMb > 0) std::printf("VRAM (GarlyFG süreci): en çok %.0f MB\n", peakVramMb);
    if (s.staleFrames > 0 || s.resyncs > 0)
        std::printf("Takılma sonrası: %llu bayat yakalama karesi yenisiyle değiştirildi, %d gerçek kare ara karesiz gösterildi\n",
                    static_cast<unsigned long long>(s.staleFrames), s.resyncs);
    if (s.intervalsTotal > 0)
        std::printf("Düzensiz sunum aralığı (> 1.5x medyan): %.1f%%\n",
                    100.0 * static_cast<double>(s.unevenTotal) / static_cast<double>(s.intervalsTotal));
    if (s.powerSaver)
        std::printf("Güç tasarrufu: açık%s | son akış ölçeği %s\n",
                    s.integratedGpu ? " (tümleşik GPU: Performans ön ayarı)" : "", flowLevelName(s.flowLevel));
    return 0;
}

}  // namespace gfg::app

#endif

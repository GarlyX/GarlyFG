// fg_livecheck - automated live mode check: starts fg_testwindow, runs a set of game mode scenarios
// (capture backends, multipliers, target FPS, latency modes, HDR pipeline, WARP as frame generation GPU,
// power saver, refresh-locked pacing) and prints one summary table.
//
//   fg_livecheck [--seconds 6] [--fps 60] [--scene game3d] [--only wgc2,dxgi3,...] [--list]
//
// The test window is closed at the end (also on Ctrl+C). Rows that need hardware this machine may not
// have (a real HDR monitor, a second GPU, moving the window between monitors) are listed as "kullanıcıda".

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include "garlyfg/live.hpp"
#include "garlyfg/timer.hpp"
#include "tool_common.hpp"

using namespace gfg;

namespace {

struct Scenario {
    const char* id;
    const char* title;
    int multiplier = 2;
    double targetFps = 0.0;  // < 0: display refresh
    int captureApi = 1;      // 1 WGC, 2 DXGI
    LatencyMode latency = LatencyMode::Low;
    int hdr = 0;
    int adapter = kAdapterAuto;
    bool powerSaver = false;
    int vblank = -1;
    QualityPreset quality = QualityPreset::Balanced;
    int flowLevel = -1;
    // Pass rule: output >= minRatio x (expected output) and no error. relaxed: only "runs on the requested
    // path and adds frames" (software rasterizer).
    double minRatio = 0.9;
    bool relaxed = false;
};

std::vector<Scenario> scenarios() {
    std::vector<Scenario> v;
    auto add = [&](Scenario s) { v.push_back(s); };
    {
        Scenario s{"wgc2", "WGC 2x"};
        add(s);
    }
    {
        Scenario s{"wgc3", "WGC 3x"};
        s.multiplier = 3;
        add(s);
    }
    {
        Scenario s{"dxgi3", "DXGI 3x"};
        s.multiplier = 3;
        s.captureApi = 2;
        add(s);
    }
    {
        Scenario s{"target", "Ekrana uyarla"};
        s.targetFps = -1.0;
        add(s);
    }
    {
        Scenario s{"ultra", "Ultra (tahmin) 2x"};
        s.latency = LatencyMode::Ultra;
        add(s);
    }
    {
        Scenario s{"hdr", "HDR (scRGB) zorla 2x"};
        s.hdr = 1;
        add(s);
    }
    {
        Scenario s{"vblank", "Tazelemeye kilitli 3x"};
        s.multiplier = 3;
        s.vblank = 1;
        add(s);
    }
    {
        Scenario s{"power", "Güç tasarrufu, ekrana uyarla"};
        s.targetFps = -1.0;
        s.powerSaver = true;
        add(s);
    }
    {
        // Software rasterizer as the frame generation GPU: exercises the cross-adapter path; it is slow,
        // so only "runs and adds frames" is required.
        Scenario s{"warp", "WARP FG GPU 2x (çapraz)"};
        s.adapter = kAdapterWarp;
        s.quality = QualityPreset::Performance;
        s.flowLevel = 3;
        s.relaxed = true;
        add(s);
    }
    return v;
}

std::atomic<bool> g_stop{false};
PROCESS_INFORMATION g_window{};

void closeTestWindow() {
    if (g_window.hProcess) {
        TerminateProcess(g_window.hProcess, 0);
        WaitForSingleObject(g_window.hProcess, 3000);
        CloseHandle(g_window.hProcess);
        CloseHandle(g_window.hThread);
        g_window = PROCESS_INFORMATION{};
    }
}

bool startTestWindow(double fps, const std::string& scene, std::string* error) {
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring dir(exe);
    dir = dir.substr(0, dir.find_last_of(L"\\/") + 1);
    std::wstring cmd = L"\"" + dir + L"fg_testwindow.exe\" --fps " + std::to_wstring(static_cast<int>(fps)) +
                       L" --scene " + std::wstring(scene.begin(), scene.end());
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    // Kill-on-close job: the test window goes away even if this tool crashes or is killed.
    static HANDLE job = [] {
        HANDLE j = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{};
        li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (j) SetInformationJobObject(j, JobObjectExtendedLimitInformation, &li, sizeof(li));
        return j;
    }();
    if (!CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr,
                        nullptr, &si, &g_window)) {
        if (error) *error = "fg_testwindow.exe başlatılamadı (fg_livecheck ile aynı klasörde olmalı)";
        return false;
    }
    if (job) AssignProcessToJobObject(job, g_window.hProcess);
    ResumeThread(g_window.hThread);
    return true;
}

struct Result {
    bool ok = false;
    std::string error;
    double captureFps = 0, outputFps = 0, expected = 0, latencyMs = 0, displayLatencyMs = 0;
    double unevenPct = 0, motionMs = 0, interpMs = 0;  // uneven: present intervals > 1.5x median (after warm-up)
    std::string api, device;
    bool hdr = false, cross = false;
    int recoveries = 0;
};

Result run(const Scenario& sc, uintptr_t hwnd, double seconds, double fps) {
    Result r;
    LiveConfig cfg;
    cfg.settings.multiplier = sc.multiplier;
    cfg.settings.adapterIndex = sc.adapter;
    cfg.settings.quality = sc.quality;
    cfg.settings.flowLevel = sc.flowLevel;
    cfg.hwnd = hwnd;
    cfg.latency = sc.latency;
    cfg.targetFps = sc.targetFps;
    cfg.captureApi = sc.captureApi;
    cfg.hdr = sc.hdr;
    cfg.vblankLock = sc.vblank;
    cfg.powerSaver = sc.powerSaver;
    cfg.alwaysShow = true;
    LiveSession live;
    if (!live.start(cfg, &r.error)) return r;
    // Warm-up (capture start, adaptive flow scale), then average one-second windows.
    const double start = nowSeconds();
    double sumCap = 0, sumOut = 0, sumLat = 0, sumDisp = 0, sumMotion = 0, sumInterp = 0;
    uint64_t uneven0 = 0, intervals0 = 0;
    int n = 0;
    while (!g_stop && nowSeconds() - start < seconds && live.running()) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        if (nowSeconds() - start < 2.5) continue;
        const LiveStats s = live.stats();
        if (s.captureFps <= 0) continue;
        sumCap += s.captureFps;
        sumOut += s.outputFps;
        sumLat += s.latencyMs;
        sumDisp += s.displayLatencyMs;
        sumMotion += s.motionMs;
        sumInterp += s.interpMs;
        if (n == 0) {
            uneven0 = s.unevenTotal;
            intervals0 = s.intervalsTotal;
        }
        ++n;
    }
    const LiveStats s = live.stats();
    live.stop();
    r.error = s.error;
    r.api = s.captureApi;
    r.device = s.device;
    r.hdr = s.hdr;
    r.cross = s.crossAdapter;
    r.recoveries = s.recoveries;
    if (n > 0) {
        r.captureFps = sumCap / n;
        r.outputFps = sumOut / n;
        r.latencyMs = sumLat / n;
        r.displayLatencyMs = sumDisp / n;
        r.motionMs = sumMotion / n;
        r.interpMs = sumInterp / n;
        const uint64_t iv = s.intervalsTotal - intervals0;
        r.unevenPct = iv ? 100.0 * static_cast<double>(s.unevenTotal - uneven0) / static_cast<double>(iv) : 0.0;
    }
    const double refresh = s.refreshHz > 1 ? s.refreshHz : 60.0;
    if (sc.targetFps != 0.0) {
        const double target = sc.targetFps > 0 ? sc.targetFps : refresh;
        r.expected = std::min(sc.powerSaver ? std::min(target, 120.0) : target, r.captureFps * 8.0);
    } else {
        r.expected = std::min(r.captureFps * sc.multiplier, sc.vblank > 0 ? refresh : 1e9);
    }
    const bool addsFrames = r.outputFps > r.captureFps * 1.2;
    if (sc.relaxed)
        r.ok = r.error.empty() && n > 0 && addsFrames && (sc.adapter != kAdapterWarp || r.cross || r.device.find("WARP") != std::string::npos);
    else
        r.ok = r.error.empty() && n > 0 && r.captureFps > fps * 0.8 && addsFrames && r.outputFps >= sc.minRatio * r.expected;
    return r;
}

}  // namespace

int main(int argc, char** argv) {
    tools::initConsole();
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    tools::Args args(argc, argv);
    const auto all = scenarios();
    if (args.has("help") || args.has("list")) {
        std::printf("fg_livecheck [--seconds 6] [--fps 60] [--scene game3d] [--only kimlik,kimlik,...] [--list]\n\nSenaryolar:\n");
        for (const auto& s : all) std::printf("  %-8s %s\n", s.id, s.title);
        return 0;
    }
    const double seconds = std::max(4.0, args.getDouble("seconds", 6.0));
    const double fps = std::max(10.0, args.getDouble("fps", 60.0));
    std::vector<Scenario> chosen;
    const auto only = tools::split(args.get("only"));
    for (const auto& s : all)
        if (only.empty() || std::find(only.begin(), only.end(), s.id) != only.end()) chosen.push_back(s);
    if (chosen.empty()) {
        std::fprintf(stderr, "HATA: --only ile eşleşen senaryo yok (--list)\n");
        return 2;
    }
    std::string reason;
    if (!liveModeSupported(&reason)) {
        std::fprintf(stderr, "HATA: oyun modu desteklenmiyor: %s\n", reason.c_str());
        return 1;
    }
    SetConsoleCtrlHandler([](DWORD) -> BOOL { g_stop = true; return TRUE; }, TRUE);
    std::string err;
    if (!startTestWindow(fps, args.get("scene", "game3d"), &err)) {
        std::fprintf(stderr, "HATA: %s\n", err.c_str());
        return 1;
    }
    CaptureWindowInfo win;
    for (int i = 0; i < 50 && !win.hwnd; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        win = findCaptureWindow("GarlyFG Test");
    }
    if (!win.hwnd) {
        closeTestWindow();
        std::fprintf(stderr, "HATA: 'GarlyFG Test' penceresi açılmadı\n");
        return 1;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(800));
    std::printf("Canlı denetim: %zu senaryo x %.0f s, test penceresi %.0f FPS (%dx%d)\n\n", chosen.size(), seconds, fps,
                win.width, win.height);
    std::fflush(stdout);

    tools::Table table({"Senaryo", "Yakalama", "Gerçek FPS", "Çıkış FPS", "Beklenen", "Gecikme", "Ekran gecikmesi",
                        "Düzensiz %", "Hareket/ara ms", "FG cihazı", "Durum"});
    int failures = 0;
    for (const auto& sc : chosen) {
        if (g_stop) break;
        std::printf("  %-30s ...", sc.title);
        std::fflush(stdout);
        const Result r = run(sc, win.hwnd, seconds, fps);
        std::printf(" %s\n", r.ok ? "OK" : "BAŞARISIZ");
        std::fflush(stdout);
        failures += r.ok ? 0 : 1;
        std::string api = r.api.empty() ? "-" : r.api;
        if (r.hdr) api += " HDR";
        if (r.cross) api += " çapraz";
        table.add({sc.title, api, tools::f2(r.captureFps, "%.1f"), tools::f2(r.outputFps, "%.1f"),
                   tools::f2(r.expected, "%.0f"), tools::f2(r.latencyMs, "%.1f ms"),
                   r.displayLatencyMs > 0 ? tools::f2(r.displayLatencyMs, "%.1f ms") : std::string("-"),
                   tools::f2(r.unevenPct, "%.1f"), tools::f2(r.motionMs, "%.2f") + "/" + tools::f2(r.interpMs, "%.2f"),
                   r.device.empty() ? std::string("-") : r.device.substr(0, 28),
                   r.ok ? "OK" : (r.error.empty() ? std::string("BAŞARISIZ") : "HATA: " + r.error.substr(0, 40))});
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
    closeTestWindow();
    std::printf("\n");
    table.print();
    std::printf("\nKullanıcıda (bu makinede otomatik denenemez): gerçek HDR monitör + HDR oyun, gerçek ikinci GPU,\n"
                "pencereyi başka monitöre taşıma (kurtarma), gerçek VRR monitör.\n");
    std::printf("%s\n", failures ? "SONUÇ: başarısız senaryo var." : "SONUÇ: tüm senaryolar geçti.");
    return failures ? 1 : 0;
}

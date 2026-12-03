#include "garlyfg/live.hpp"

#include <windows.h>
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")
#include <dxgi1_6.h>
#include <dwmapi.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <mutex>
#include <thread>

#include "d3d11/d3d11_interpolator.hpp"
#include "garlyfg/frame_pacer.hpp"
#include "garlyfg/gpu_info.hpp"
#include "garlyfg/timer.hpp"
#include "live/overlay_presenter.hpp"
#include "live/dxgi_capture.hpp"
#include "live/vblank_tracker.hpp"
#include "live/wgc_capture.hpp"

#include "live/capture_any.hpp"
#include "live/system_info.hpp"
namespace gfg {

namespace {

constexpr double kPowerSaverMaxFps = 120.0;  // adaptive output cap in power saver mode

// Sleep most of the way, spin the rest (timer resolution is 1 ms while the D3D11 backend lives).
void waitUntil(double t, const std::atomic<bool>& stop) {
    for (;;) {
        if (stop) return;
        const double d = t - nowSeconds();
        if (d <= 0.0) return;
        if (d > 0.002) Sleep(static_cast<DWORD>((d - 0.0015) * 1000.0));
        else std::this_thread::yield();
    }
}

// Explains the most common reasons why the output rate falls short of the expected rate.
// capFps: the frame rate cap to suggest (decided once per session by the caller, so the advice does not change from
// one second to the next; 0 = derive it from this window).
std::string diagnose(const LiveStats& s, double expectedOut, int capFps = 0) {
    if (s.outputFps <= 1.0 || s.captureFps <= 1.0) return {};
    const double frameMs = 1000.0 / s.outputFps;
    // Present() takes far longer than usual (< 1 ms) and the output falls short. Two causes look the same from here:
    // - the GPU is saturated by the game: Present waits behind the game's work and generated frames miss their
    //   slot (The Last of Us Part I, 1080p, GPU 85-89 % without GarlyFG: 60 -> 75 FPS at 2x, Present 4-14 ms);
    //   frame generation needs headroom, which a frame rate cap in the game gives;
    // - a driver frame cap on background applications (NVIDIA "Background Application Max Frame Rate"), which
    //   pins Present while the game, not the overlay, owns the foreground.
    // The earlier text blamed only the driver cap, also on machines where it is off.
    if ((s.presentMs > 2.0 || s.presentMs > 0.6 * frameMs) && s.outputFps < expectedOut * 0.85) {
        const int cap = capFps > 0 ? capFps : std::max(30, static_cast<int>(s.captureFps * 0.85 / 5.0) * 5);
        char b[512];
        std::snprintf(b, sizeof(b),
                      "Sunum %.1f ms sürüyor, çıkış %.0f / %.0f FPS: ekran kartı oyunla dolu olabilir (oyunda FPS "
                      "sınırı koyun, ör. %d) ya da sürücünün arka plan FPS sınırı açık (NVIDIA: 3B ayarları > "
                      "'Arka Plan Uygulaması Maks. Kare Hızı' = Kapalı)",
                      s.presentMs, s.outputFps, expectedOut, cap);
        return b;
    }
    // No warning when the output exceeds the display refresh: the multiplier is the user's choice.
    return {};
}

}  // namespace
const char* toString(LatencyMode m) {
    switch (m) {
        case LatencyMode::Low: return "düşük";
        case LatencyMode::Balanced: return "dengeli";
        case LatencyMode::Smooth: return "pürüzsüz";
        case LatencyMode::Ultra: return "ultra";
        case LatencyMode::Auto: return "otomatik";
    }
    return "?";
}

double latencyBias(LatencyMode m) {
    switch (m) {
        case LatencyMode::Low: return 0.5;
        case LatencyMode::Balanced: return 0.12;
        case LatencyMode::Smooth: return 0.02;
        case LatencyMode::Ultra: return 0.5;
        case LatencyMode::Auto: return 0.5;
    }
    return 0.12;
}

bool liveModeSupported(std::string* reason) {
    // Windows.Graphics.Capture for windows needs Windows 10 1903 (build 18362).
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    auto fn = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"));
    OSVERSIONINFOW v{};
    v.dwOSVersionInfoSize = sizeof(v);
    if (fn && fn(&v) == 0 && (v.dwMajorVersion < 10 || (v.dwMajorVersion == 10 && v.dwBuildNumber < 18362))) {
        if (reason) *reason = "Windows 10 1903 veya üstü gerekli";
        return false;
    }
    return true;
}

// Modules on the call stack of a (stuck) thread, innermost first: tells which component a blocking call waits in
// (system DLL, driver, or a third-party overlay hook) without symbols. The thread is suspended while walked.
std::string threadModuleStack(HANDLE thread) {
    std::string out;
    if (SuspendThread(thread) == static_cast<DWORD>(-1)) return out;
    CONTEXT ctx{};
    ctx.ContextFlags = CONTEXT_FULL;
    if (GetThreadContext(thread, &ctx)) {
        static bool symInit = SymInitialize(GetCurrentProcess(), nullptr, TRUE) != FALSE;
        (void)symInit;
        STACKFRAME64 f{};
        f.AddrPC.Offset = ctx.Rip;
        f.AddrPC.Mode = AddrModeFlat;
        f.AddrFrame.Offset = ctx.Rbp;
        f.AddrFrame.Mode = AddrModeFlat;
        f.AddrStack.Offset = ctx.Rsp;
        f.AddrStack.Mode = AddrModeFlat;
        std::string last;
        for (int i = 0; i < 48; ++i) {
            if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, GetCurrentProcess(), thread, &f, &ctx, nullptr,
                             SymFunctionTableAccess64, SymGetModuleBase64, nullptr) ||
                f.AddrPC.Offset == 0)
                break;
            HMODULE mod = nullptr;
            char name[MAX_PATH] = "?";
            if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   reinterpret_cast<LPCSTR>(f.AddrPC.Offset), &mod) && mod) {
                char path[MAX_PATH];
                if (GetModuleFileNameA(mod, path, MAX_PATH)) {
                    const char* base = std::strrchr(path, '\\');
                    std::snprintf(name, sizeof(name), "%s", base ? base + 1 : path);
                }
            }
            // Function names where the PDB / export table has them (dbghelp falls back to exports).
            char symBuf[sizeof(SYMBOL_INFO) + 128] = {};
            auto* sym = reinterpret_cast<SYMBOL_INFO*>(symBuf);
            sym->SizeOfStruct = sizeof(SYMBOL_INFO);
            sym->MaxNameLen = 127;
            DWORD64 disp = 0;
            std::string entry = name;
            if (SymFromAddr(GetCurrentProcess(), f.AddrPC.Offset, &disp, sym)) entry += std::string("!") + sym->Name;
            if (entry == last) continue;
            last = entry;
            if (!out.empty()) out += " > ";
            out += entry;
        }
    }
    ResumeThread(thread);
    return out;
}

// --- start-up helpers of runOnce() -------------------------------------------------------------------
// Integrated GPU (little dedicated memory; WARP counts too): shares power and bandwidth with the game.
bool isIntegratedGpu(ID3D11Device* device) {
    Microsoft::WRL::ComPtr<IDXGIDevice> dd;
    Microsoft::WRL::ComPtr<IDXGIAdapter> fa;
    DXGI_ADAPTER_DESC desc{};
    return SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dd))) && SUCCEEDED(dd->GetAdapter(&fa)) &&
           SUCCEEDED(fa->GetDesc(&desc)) && desc.DedicatedVideoMemory < (size_t{1} << 30);
}

// The game saturates the GPU: ask the scheduler to run our (short) compute work first, and never let the CPU
// queue more than one frame ahead (queued frames are latency). Positive priorities may need privileges, so
// try from high to low. Returns the accepted priority (0 = default).
int raiseGpuPriority(ID3D11Device* device) {
    Microsoft::WRL::ComPtr<IDXGIDevice1> dxgi;
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(&dxgi)))) return 0;
    dxgi->SetMaximumFrameLatency(1);
    // GARLYFG_GPU_PRIORITY=0..7 caps the priority (A/B; in The Last of Us 7 and 0 gave the same game FPS).
    const char* env = std::getenv("GARLYFG_GPU_PRIORITY");
    const int top = env ? std::clamp(std::atoi(env), 0, 7) : 7;
    for (int p = top; p > 0; --p)
        if (SUCCEEDED(dxgi->SetGPUThreadPriority(p))) return p;
    return 0;
}

// Display GPU of the target's monitor, cross-adapter flag and HAGS (on the GPU that drives the monitor).
void fillAdapterStats(LiveStats& st, ID3D11Device* device, HWND target) {
    std::string dname;
    LUID dl{};
    Microsoft::WRL::ComPtr<IDXGIDevice> dd;
    Microsoft::WRL::ComPtr<IDXGIAdapter> fa;
    DXGI_ADAPTER_DESC fdesc{};
    if (displayAdapter(MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST), dname, dl) &&
        SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dd))) && SUCCEEDED(dd->GetAdapter(&fa)) &&
        SUCCEEDED(fa->GetDesc(&fdesc))) {
        st.displayGpu = dname;
        st.crossAdapter = fdesc.AdapterLuid.LowPart != dl.LowPart || fdesc.AdapterLuid.HighPart != dl.HighPart;
        st.hags = queryHags(dl);
    } else if (fa) {
        st.hags = queryHags(fdesc.AdapterLuid);
    }
}

// Starts the requested capture API with its fallback (DXGI <-> WGC). note: why the other API is used.
bool startCapture(live::CaptureAny& capture, ID3D11Device* device, HWND target, int api, bool hdr,
                  std::string& note, std::string& error) {
    std::string werr, derr;
    bool ok = false;
    if (api == 2) {
        ok = capture.useDxgi = capture.dxgi.start(device, target, &derr, hdr);
        if (!ok) ok = capture.wgc.start(device, target, &werr, 2, hdr);
    } else {
        ok = capture.wgc.start(device, target, &werr, 2, hdr);
        if (!ok && api == 0) ok = capture.useDxgi = capture.dxgi.start(device, target, &derr, hdr);
    }
    if (!ok) {
        error = !werr.empty() ? werr : derr;
        return false;
    }
    if (api == 2 && !capture.useDxgi) note = "DXGI çoğaltma kullanılamadı (" + derr + "), WGC kullanılıyor";
    return true;
}

// Uneven presents of one statistics window: intervals longer than 1.5x their median (the graph's red bars).
void countUneven(const std::vector<float>& intervals, LiveStats& st) {
    st.uneven = 0;
    st.worstIntervalMs = 0.0;
    if (intervals.size() < 3) return;
    std::vector<float> sorted = intervals;
    std::nth_element(sorted.begin(), sorted.begin() + sorted.size() / 2, sorted.end());
    const float median = sorted[sorted.size() / 2];
    for (float v : intervals) {
        if (v > 1.5f * median) ++st.uneven;
        st.worstIntervalMs = std::max(st.worstIntervalMs, static_cast<double>(v));
    }
    st.unevenTotal += static_cast<uint64_t>(st.uneven);
    st.intervalsTotal += intervals.size();
}

// Automatic flow scale: keep GarlyFG's GPU work under ~80 % of the game's frame interval (40 % with the power
// saver), climb back when there is plenty of room; the caller adds a 3 s cooldown. Returns the level to switch
// to, or -1 to stay.
int autoFlowStep(double workMs, double budgetMs, bool powerSaver, int level, int finestAllowed) {
    const double high = powerSaver ? 0.40 : 0.80, low = powerSaver ? 0.15 : 0.35;
    if (workMs > high * budgetMs && level < 3) return level + 1;
    if (workMs < low * budgetMs && level > finestAllowed) return level - 1;
    return -1;
}

struct LiveSession::Impl {
    LiveConfig cfg;
    std::thread thread;
    std::atomic<bool> stop{false};
    std::atomic<bool> running{false};
    std::atomic<bool> counterVisible{true};
    std::mutex styleMutex;
    CounterStyle counterStyle;    // guarded by styleMutex
    std::atomic<bool> styleChanged{false};
    // The (potentially blocking) call the session thread is in: reported when stop() has to abandon it.
    std::atomic<const char*> phase{"başlatma"};
    mutable std::mutex mutex;
    LiveStats stats;
    std::atomic<double> stepSince{0.0};  // when the current start-up step began (stalled start-up warning)

    void setStatus(const std::string& s) {
        std::lock_guard<std::mutex> lk(mutex);
        stats.status = s;
    }
    // Start-up step: shown in the status line (the app logs it and reports a step that takes too long).
    // GARLYFG_TEST_STARTUP_STALL=<n>: step n waits until stopped; -<n>: step n never returns, like a system call
    // that hangs (tests the app's watchdog and the non-blocking stop).
    void step(int n, const std::string& s) {
        setStatus(s);
        stepSince = nowSeconds();
        static const int stall = std::getenv("GARLYFG_TEST_STARTUP_STALL") ? std::atoi(std::getenv("GARLYFG_TEST_STARTUP_STALL")) : 0;
        if (stall == n)
            while (!stop) std::this_thread::sleep_for(std::chrono::milliseconds(20));
        if (stall == -n)
            for (;;) std::this_thread::sleep_for(std::chrono::seconds(1));
    }
    void fail(const std::string& e) {
        std::lock_guard<std::mutex> lk(mutex);
        stats.error = e;
        stats.status = "hata";
    }
    // Phase 19: why runOnce() ended - a restart rebuilds device, capture and overlay.
    enum class Restart { None, DeviceLost, MonitorChanged };
    void run();
    Restart runOnce(bool simulateLoss);
};

void LiveSession::Impl::run() {
    // GARLYFG_TEST_DEVICE_LOSS=<seconds>: pretend the GPU was reset once (tests the recovery path; a real
    // TDR cannot be triggered on purpose from D3D11).
    const char* sim = std::getenv("GARLYFG_TEST_DEVICE_LOSS");
    bool simulate = sim && std::atof(sim) > 0.0;
    int quickFailures = 0;
    while (!stop) {
        const double t0 = nowSeconds();
        const Restart r = runOnce(simulate);
        simulate = false;
        if (r == Restart::None || stop) break;
        // Several restarts in a row without a working session: give up instead of looping.
        quickFailures = nowSeconds() - t0 < 3.0 ? quickFailures + 1 : 0;
        {
            std::lock_guard<std::mutex> lk(mutex);
            ++stats.recoveries;
            stats.lastRecovery = r == Restart::DeviceLost ? "GPU sıfırlandı (TDR / sürücü)" : "monitör değişti";
            stats.status = stats.lastRecovery + ", yeniden kuruluyor";
            stats.error.clear();
        }
        if (quickFailures >= 5) {
            fail("yeniden kurulum 5 kez üst üste başarısız oldu");
            break;
        }
        for (int i = 0; i < 10 && !stop; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

LiveSession::Impl::Restart LiveSession::Impl::runOnce(bool simulateLoss) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    // Opt out of Windows 11 power throttling (EcoQoS) and keep the 1 ms timer resolution honoured
    // even when the console is not in front: live mode is a real-time workload.
    PROCESS_POWER_THROTTLING_STATE pt{};
    pt.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    pt.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED | PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
    pt.StateMask = 0;
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &pt, sizeof(pt));
    const HWND target = reinterpret_cast<HWND>(cfg.hwnd);
    if (!IsWindow(target)) {
        fail("hedef pencere bulunamadı");
        return Restart::None;
    }
    {
        std::lock_guard<std::mutex> lk(mutex);
        stats.target = windowTitle(target);
        stats.refreshHz = displayRefreshHz(target);
    }
    // A minimized window has no content (WGC hands out its 146x28 title bar, and a restart after a settings change
    // built the whole pipeline for that size, then reported "exclusive full screen" 10 s later): wait until it is
    // restored.
    if (IsIconic(target)) {
        {
            std::lock_guard<std::mutex> lk(mutex);
            stats.minimized = true;
        }
        setStatus("oyun penceresi simge durumunda, geri açılması bekleniyor");
        while (!stop && IsWindow(target) && IsIconic(target)) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (stop) return Restart::None;
        if (!IsWindow(target)) {
            fail("hedef pencere kapandı");
            return Restart::None;
        }
        std::lock_guard<std::mutex> lk(mutex);
        stats.minimized = false;
    }

    FGSettings s = cfg.settings;
    s.backend = BackendType::D3D11;
    // Async: stages are queued without waiting for the GPU (lower latency under heavy game load);
    // GPU times come from timestamp queries (see the frame loop).
    s.gpuTiming = !cfg.asyncGpu;
    s.multiplier = std::clamp(s.multiplier, kMinMultiplier, kMaxMultiplier);
    const int m = s.multiplier;
    // Flow scale: fixed, or (flowLevel < 0) start at the preset's level and adapt to the GPU budget.
    const bool autoFlow = cfg.settings.flowLevel < 0;
    int finestAllowed = autoFlow ? presetFlowLevel(s.quality) : cfg.settings.flowLevel;
    int flowLevel = finestAllowed;
    int pendingFlow = -1;          // level to switch to at the top of the next iteration
    double lastFlowChange = nowSeconds();
    s.flowLevel = flowLevel;

    D3D11Interpolator fg;
    fg.setSharedDevice(true);  // created at app launch (prewarm): no device creation while the game fills the GPU
    const bool hdr = cfg.hdr > 0 || (cfg.hdr < 0 && monitorIsHdr(MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST)));
    fg.setColorFormat(hdr ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_B8G8R8A8_UNORM);
    const RECT bounds = live::visibleWindowBounds(target);
    int fgW = std::max(16, static_cast<int>(bounds.right - bounds.left));
    int fgH = std::max(16, static_cast<int>(bounds.bottom - bounds.top));
    std::string err;
    step(1, "GPU kaynakları hazırlanıyor (" + std::to_string(fgW) + "x" + std::to_string(fgH) + ")");
    if (stop) return Restart::None;
    if (!fg.initialize(fgW, fgH, s, &err)) {
        fail(err);
        return Restart::None;
    }
    // Power saver: an integrated GPU (little dedicated memory; WARP counts too) shares power and memory
    // bandwidth with the game, so it always runs the Performance preset.
    const bool integratedGpu = isIntegratedGpu(fg.device());
    // The cheapest interpolation path (5 candidates, bilinear) only where the power saver needs it, on an
    // integrated GPU: on a discrete GPU it smeared The Last of Us Part I at 29 FPS (running + camera turn).
    if (cfg.powerSaver && integratedGpu && (s.quality != QualityPreset::Performance || !s.lightInterp)) {
        s.quality = QualityPreset::Performance;
        s.lightInterp = true;
        if (autoFlow) finestAllowed = flowLevel = s.flowLevel = presetFlowLevel(s.quality);
        if (!fg.initialize(fgW, fgH, s, &err)) {
            fail(err);
            return Restart::None;
        }
    }
    const int gpuPriority = raiseGpuPriority(fg.device());
    {
        std::lock_guard<std::mutex> lk(mutex);
        stats.device = fg.deviceName();
        fillAdapterStats(stats, fg.device(), target);
        stats.gpuPriority = gpuPriority;
    }

    live::CaptureAny capture;
    std::string captureNote;  // persistent notice (capture fallback); diagnose() hints take precedence
    step(2, cfg.captureApi == 2 ? "yakalama başlatılıyor (DXGI)" : "yakalama başlatılıyor (WGC)");
    if (stop) return Restart::None;
    {
        std::string capErr;
        if (!startCapture(capture, fg.device(), target, cfg.captureApi, hdr, captureNote, capErr)) {
            fail(capErr);
            return Restart::None;
        }
        std::lock_guard<std::mutex> lk(mutex);
        stats.captureApi = capture.useDxgi ? "DXGI" : "WGC";
        stats.hdr = hdr;
        stats.warning = captureNote;
    }
    live::OverlayPresenter overlay;
    step(3, "overlay oluşturuluyor");
    if (stop) return Restart::None;
    if (!overlay.create(fg.device(), &err, hdr)) {
        fail(err);
        return Restart::None;
    }
    // Duplication sees the whole monitor: without this GarlyFG would capture (and interpolate) its own output.
    // Windows before 10 2004 cannot exclude a window: fall back to WGC instead of giving up.
    if (capture.useDxgi && !overlay.setExcludeFromCapture(true)) {
        capture.dxgi.stop();
        capture.useDxgi = false;
        std::string werr;
        if (!capture.wgc.start(fg.device(), target, &werr, 2, hdr)) {
            fail("overlay yakalamadan hariç tutulamadı (Windows 10 2004+ gerekir) ve WGC başlatılamadı: " + werr);
            return Restart::None;
        }
        captureNote = "overlay DXGI yakalamasından hariç tutulamadı (Windows 10 2004+ gerekir), WGC kullanılıyor";
        std::lock_guard<std::mutex> lk(mutex);
        stats.captureApi = "WGC";
        stats.warning = captureNote;
    }
    setStatus("ilk kare bekleniyor");
    stepSince = 0.0;  // start-up done; waiting for the game is not a stall
    const bool adaptive = cfg.targetFps != 0.0;
    overlay.setCounterStyle(cfg.counter);
    styleChanged = false;
    {
        CounterValues cv;
        cv.multiplier = adaptive ? 0 : m;
        overlay.setCounter(cv, counterVisible);
    }

    FramePacer pacer(m, latencyBias(cfg.latency));
    // Extrapolation only in Ultra (user's choice: clean image first). Interpolation holds each real frame for
    // (1 - 1/ratio) of the game's frame interval (The Last of Us Part I at 38 FPS, 2x: 15 ms, 19 ms to the display;
    // 3x: 22 / 30 ms), which a 10 ms latency budget could only meet by extrapolating. On game-like 3D content
    // (game3d, exact ground truth) extrapolation measured 3-4 dB under interpolation at every motion level and tore
    // repeated patterns (window grids, fences) even in slow motion, so the budget is off by default.
    // GARLYFG_LATENCY_BUDGET=1 turns it on for tests: extrapolate unless interpolation fits 10 ms or the image moves
    // fast (then interpolate).
    constexpr double kLatencyBudgetMs = 10.0;
    const char* budgetEnv = std::getenv("GARLYFG_LATENCY_BUDGET");
    const bool latencyBudget = cfg.latency != LatencyMode::Ultra && budgetEnv && budgetEnv[0] == '1';
    // Fast-motion guard: while the image moves fast, interpolate instead of predicting. Also in Ultra: its prediction
    // tore the character and blocked window frames on fast camera turns in The Last of Us (-2.5 dB on the 125-degree
    // flick corpus); a fast turn now costs the interpolation latency for its duration instead of a torn image.
    // GARLYFG_ULTRA_ALWAYS_PREDICT=1 keeps Ultra predicting always (A/B).
    const char* ultraEnv = std::getenv("GARLYFG_ULTRA_ALWAYS_PREDICT");
    const bool motionGuard = latencyBudget || (cfg.latency == LatencyMode::Ultra && !(ultraEnv && ultraEnv[0] == '1'));
    fg.setMotionSummary(motionGuard);
    bool extrapolating = cfg.latency == LatencyMode::Ultra || latencyBudget;
    double displayOverheadMs = 5.0;  // present -> shown, learned from the display statistics
    int slowWindows = 0, fastWindows = 0;
    // Clean image first (user's choice): extrapolation smears edges on fast camera turns (The Last of Us, dark streaks
    // at door frames and pillars), so while the image moves fast the budget's extrapolation pauses and the frames are
    // interpolated - 15-30 ms for those moments instead of 2-9 ms. Measured per real frame from the motion vectors
    // (90th percentile, share of the frame width per real frame); back to extrapolation after 8 calm frames. On the
    // game3d scene (30 FPS, exact ground truth) extrapolation stayed at 30-34 dB below 1.2 % and fell to 23-29 dB
    // above it, always ~3 dB under interpolation.
    // Ultra keeps predicting through ordinary camera motion (Red Dead Redemption 2 on horseback: 0.9-1.2 % per frame
    // all the time, which at the budget's thresholds made Ultra interpolate - 12 ms instead of ~3 ms) and switches only
    // on clear flicks, where its prediction tears.
    const bool ultraGuard = cfg.latency == LatencyMode::Ultra;
    const double kFastMotion = ultraGuard ? 0.025 : 0.012, kCalmMotion = ultraGuard ? 0.015 : 0.006;
    bool budgetExtrapolate = extrapolating;  // what the latency budget wants
    bool fastMotion = false;
    int calmFrames = 0;
    double motionShare = 0.0;
    // The fallback stays the user's while extrapolating: it was raised to 0.5 there (The Last of Us at ~30 FPS,
    // doubled edges on fast turns), but its blend of the warped and the unwarped newest frame showed content twice,
    // half transparent, on fast flicks (game3d test window); fast motion is now interpolated instead. Measured on
    // game3d / The Last of Us recordings, extrapolation with fallback 0 vs 0.5: 30.68 / 30.71 dB, 21.91 / 22.09 dB.
    pacer.setExtrapolate(extrapolating);
    // Target-FPS mode: the output follows the display refresh (or a fixed rate) with a fractional multiplier.
    // Half refresh while the GPU is full ("Ekrana uyarla" only): at 200 Hz each frame has 5 ms, and with the game
    // saturating the GPU Present alone took 3-4 ms, so frames kept slipping to the next refresh (The Last of Us
    // Part I: 48-63 uneven intervals per second, the red bars). At half the refresh every frame stays exactly two
    // refreshes and half as many presents leave GPU time to the game. GARLYFG_NO_HALF_RATE=1 disables it (A/B).
    const char* noHalfEnv = std::getenv("GARLYFG_NO_HALF_RATE");
    const bool halfRateAllowed = cfg.targetFps < 0 && !(noHalfEnv && noHalfEnv[0] == '1');
    bool halfRate = false;
    int busyWindows = 0, idleWindows = 0;
    auto targetRate = [&](double refreshHz) {
        double rate = cfg.targetFps > 0 ? cfg.targetFps : refreshHz > 1.0 ? refreshHz : 60.0;
        if (halfRate) rate *= 0.5;
        return cfg.powerSaver ? std::min(rate, kPowerSaverMaxFps) : rate;
    };
    double refreshNow = stats.refreshHz;
    if (adaptive) pacer.setTarget(targetRate(refreshNow), std::max(1.0, cfg.maxRatio));
    // Refresh-locked pacing: costs ~one margin of latency, removes present-jitter judder; automatic mode
    // keeps it off for the Low latency mode.
    // Measured (Oturum 4): waiting for the refresh boundary delays the loop and costs capture frames
    // (3x/60: 145.6 vs 162.0 FPS), so it is opt-in only (--vblank on) until the loop is decoupled.
    const bool wantVblank = cfg.vblankLock > 0;
    live::VblankTracker vblank;
    const bool vblankOk = wantVblank && vblank.start(MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST), displayRefreshHz(target));
    uint64_t pairIndex = 0;
    const char* syncEnv = std::getenv("GARLYFG_SYNC_TIMING");
    const bool syncTiming = syncEnv && syncEnv[0] == '1';
    if (!syncTiming && cfg.asyncGpu) fg.setTimestampTiming(true);
    double lastMotionMs = 0, lastInterpMs = 0;
    double lastSampleTime = 0;
    std::vector<PresentSlot> slots;
    bool haveFrame = false;
    double windowStart = nowSeconds();
    uint64_t windowCaptures = 0, windowPresents = 0, windowHidden = 0;
    double slotCostEma = 0.0;      // CPU time of one output frame (interpolate + draw + Present), fed to the pacer
    int presentWarnWindows = 0;    // consecutive windows with the "Sunum ... ms" symptom
    std::string presentWarning;    // issued once per session, then kept as is
    double captureFpsEma = 0.0;

    double presentSum = 0, acquireSum = 0, pushSum = 0;
    uint64_t presentCount = 0, acquireCount = 0, pushCount = 0;
    double captureAgeSum = 0;  // capture timestamp -> frame ready on the GPU queue
    uint64_t captureAgeCount = 0;
    double queueLatSum = 0;  // pacer queue latency of the real frames of the current 1 s window
    uint64_t queueLatCount = 0;
    double dispLatSum = 0;
    int dispLatCount = 0;
    // Output frame intervals for the overlay frame-time graph (Phase 18).
    float graphRing[32] = {};
    int graphN = 0, graphHead = 0;
    double lastPresentAt = 0.0, lastGraphPush = 0.0;
    std::vector<float> windowIntervals;  // present intervals of the current 1 s statistics window
    auto presentFrame = [&](bool visible, double tag = -1.0) {
        const double pnow = nowSeconds();
        if (lastPresentAt > 0.0 && visible) windowIntervals.push_back(static_cast<float>((pnow - lastPresentAt) * 1000.0));
        if (lastPresentAt > 0.0) {
            graphRing[graphHead] = static_cast<float>((pnow - lastPresentAt) * 1000.0);
            graphHead = (graphHead + 1) % 32;
            graphN = std::min(graphN + 1, 32);
        }
        lastPresentAt = pnow;
        if (styleChanged.exchange(false)) {
            std::lock_guard<std::mutex> lk(styleMutex);
            overlay.setCounterStyle(counterStyle);
        }
        if (counterVisible && pnow - lastGraphPush > 0.25 && graphN > 0) {
            float ordered[32];
            for (int k = 0; k < graphN; ++k) ordered[k] = graphRing[(graphHead - graphN + k + 64) % 32];
            const double outRate = stats.outputFps > 1.0 ? stats.outputFps : 60.0;
            overlay.setGraph(ordered, graphN, static_cast<float>(1000.0 / outRate));
            lastGraphPush = pnow;
        }
        Timer pt;
        if (visible) {
            phase = "overlay.present";
            overlay.present(tag);
            phase = "overlay.pollDisplayLatency";
            overlay.pollDisplayLatency(dispLatSum, dispLatCount);
        }
        presentSum += pt.ms();
        ++presentCount;
        // Only what reached the screen counts as output: with the overlay hidden (game not in front) the frames were
        // still generated and "presented" here, and the output read 140 FPS while nothing was shown.
        if (visible) ++windowPresents;
        else ++windowHidden;
    };

    // A real frame that arrived while predicted frames of the previous one were still waiting (see the slot loop).
    live::WgcCapture::Frame pendingFrame;
    bool havePending = false;
    Restart restart = Restart::None;
    const HMONITOR startMonitor = MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST);
    const double sessionStart = nowSeconds();
    double lastHealthCheck = sessionStart;
    const char* simEnv = std::getenv("GARLYFG_TEST_DEVICE_LOSS");
    const double simAfter = simulateLoss && simEnv ? std::atof(simEnv) : 0.0;
    // Statistics of a second without processed frames (game paused, or the overlay hidden).
    auto idleStats = [&]() {
        const double now = nowSeconds();
        if (now - windowStart < 1.0) return;
        std::lock_guard<std::mutex> lk(mutex);
        stats.captureFps = windowCaptures / (now - windowStart);
        stats.outputFps = windowPresents / (now - windowStart);
        stats.overlayVisible = overlay.visible();
        stats.minimized = IsIconic(target) != FALSE;
        if (!stats.overlayVisible && !stats.minimized) stats.status = "oyun önde değil (overlay gizli)";
        if (windowPresents == 0) stats.displayLatencyMs = 0.0;
        windowStart = now;
        windowCaptures = windowPresents = windowHidden = 0;
        windowIntervals.clear();
    };
    while (!stop) {
        // Phase 19: GPU reset (TDR, driver update) or the game moved to another monitor -> rebuild everything.
        if (nowSeconds() - lastHealthCheck > 0.25) {
            lastHealthCheck = nowSeconds();
            if (FAILED(fg.device()->GetDeviceRemovedReason()) || (simAfter > 0.0 && lastHealthCheck - sessionStart > simAfter)) {
                restart = Restart::DeviceLost;
                break;
            }
            if (IsWindow(target) && MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST) != startMonitor) {
                restart = Restart::MonitorChanged;
                break;
            }
        }
        if (pendingFlow >= 0 && fgW > 0) {
            // Auto flow scale step: rebuild resources (device and cached shaders are kept).
            flowLevel = pendingFlow;
            pendingFlow = -1;
            s.flowLevel = flowLevel;
            if (!fg.initialize(fgW, fgH, s, &err)) {
                fail(err);
                break;
            }
            pacer.reset(m);
            lastFlowChange = nowSeconds();
        }
        phase = "overlay.pumpMessages";
        overlay.pumpMessages();
        if (!IsWindow(target) || capture.closed()) {
            setStatus("hedef pencere kapandı");
            break;
        }
        const bool visible = haveFrame && (cfg.alwaysShow || GetForegroundWindow() == target);
        phase = "overlay.track";
        overlay.track(target, visible);

        live::WgcCapture::Frame frame;
        Timer acq;
        phase = "capture.acquire";
        const bool fromPending = havePending;
        if (havePending) frame = pendingFrame;
        havePending = false;
        pendingFrame = {};
        const bool got = fromPending || capture.acquire(frame, 50);
        if (got && !fromPending) {
            acquireSum += acq.ms();
            ++acquireCount;
        }
        if (!got) {
            // No new content (game paused / static): keep the last presented frame.
            idleStats();
            continue;
        }
        // Minimized: WGC delivers the 146x28 title bar. Keep the pipeline as it is and wait for the window to return.
        if (IsIconic(target) || frame.width < 64 || frame.height < 64) {
            capture.release();
            std::lock_guard<std::mutex> lk(mutex);
            stats.minimized = IsIconic(target) != FALSE;
            stats.status = "oyun penceresi simge durumunda, geri açılması bekleniyor";
            stats.overlayVisible = false;
            continue;
        }
        // Stale frame: while this loop was stuck (a slow Present at start-up, a stall in the driver) the capture pool
        // filled up and dropped the game's newer frames, so the newest frame it has can be hundreds of ms old (The Last
        // of Us start-up: 100-730 ms). Wait briefly for the next one instead of showing and interpolating old content.
        if (!fromPending && haveFrame && frame.time > 0.0 && pacer.isStale(frame.time, nowSeconds())) {
            const int waitMs = std::clamp(static_cast<int>(pacer.estimatedInterval() * 1500.0) + 5, 5, 60);
            phase = "capture.acquireNewer";
            if (capture.acquireNewer(frame, waitMs)) {
                std::lock_guard<std::mutex> lk(mutex);
                ++stats.staleFrames;
            }
        }
        windowCaptures += 1 + static_cast<uint64_t>(frame.dropped);  // source (game) frame rate

        if (frame.width != fgW || frame.height != fgH) {
            // Content size changed (first frame or window resized): rebuild resources.
            fgW = frame.width;
            fgH = frame.height;
            if (!fg.initialize(fgW, fgH, s, &err)) {
                fail(err);
                break;
            }
            pacer.reset(m);
        }
        double arrival = frame.time;
        const double now = nowSeconds();
        if (arrival <= 0.0 || std::abs(arrival - now) > 1.0) arrival = now;  // clock sanity

        // GPU timings come from timestamp queries read a few frames later: the loop never waits for the GPU.
        // GARLYFG_SYNC_TIMING=1 restores the old sampling (every 30th frame and once a second the loop waited
        // for the GPU after every pass, which delayed that frame's schedule and, under game load, also timed
        // the wait behind the game's GPU work).
        const bool sample = syncTiming && (!cfg.asyncGpu || (pairIndex++ % 30) == 0 || nowSeconds() - lastSampleTime > 1.0);
        if (sample) lastSampleTime = nowSeconds();
        fg.setGpuTiming(sample || !cfg.asyncGpu);
        Timer proc;
        // Hidden overlay (the game is not in front): nothing reaches the screen, so the frame is not processed at all.
        // Pushing frames and running motion estimation without ever presenting grew the process memory by ~0.6 MB a
        // minute (the driver reclaims at Present; a 10 min run hidden most of the time: 115 -> 121 MB). The game's frame
        // rate is still counted; the first frame after the game returns is shown alone (the pacer's hitch rule).
        if (haveFrame && !overlay.visible()) {
            capture.release();
            idleStats();
            continue;
        }
        phase = "fg.pushTexture";
        fg.pushTexture(frame.texture.Get());
        // From the capture timestamp: a frame picked up late (the loop was still presenting) is ready only now.
        const double pushCpu = proc.seconds();
        const double processing = std::max(pushCpu, nowSeconds() - arrival);
        // Two separate numbers: the CPU time of the hand-off, and how old the frame is when it is ready. The report
        // used to call `processing` the "transfer (CPU)": with --hdr on it read 10.5 ms, which was the age of the
        // capture (DWM converting to FP16 for an SDR monitor), not CPU work.
        if (!sample) {  // sampled frames wait for the GPU; only the asynchronous hand-off is the push cost
            pushSum += pushCpu * 1000.0;
            ++pushCount;
        }
        captureAgeSum += processing * 1000.0;
        ++captureAgeCount;
        capture.release();
        haveFrame = true;
        if (motionGuard) {
            float p90 = 0.0f;
            if (fg.motionSummary(p90) && fgW > 0) {
                motionShare = p90 / static_cast<double>(fgW);
                if (!fastMotion && motionShare > kFastMotion) {
                    fastMotion = true;
                    calmFrames = 0;
                } else if (fastMotion) {
                    calmFrames = motionShare < kCalmMotion ? calmFrames + 1 : 0;
                    if (calmFrames >= 8) fastMotion = false;
                }
            }
            const bool want = budgetExtrapolate && !fastMotion;
            if (want != extrapolating) {
                if (!want) pacer.skipGeneratedOnce();
                extrapolating = want;
                pacer.setExtrapolate(want);
            }
        }

        if (!fg.hasPair()) {
            overlay.draw(fg.newestFrameSRV());
            presentFrame(overlay.visible());
            continue;
        }

        if (vblankOk) {
            double period = 0, last = 0;
            if (vblank.get(period, last)) pacer.setDisplay(period, last, true);
        }
        pacer.onRealFrame(arrival, processing, slots, frame.dropped + 1);
        double interpSum = 0;
        int interpCount = 0;
        double slotWork = 0.0;  // seconds spent working (not waiting) for the slots of this real frame
        int slotsDone = 0;
        bool slotsVisible = false;
        for (const PresentSlot& slot : slots) {
            if (stop) break;
            const double slotStart = nowSeconds();
            double waited = 0.0;
            const bool generated = std::fabs(slot.t - 1.0f) > 0.001f;  // t = 1: the real frame
            if (generated) {
                phase = "fg.interpolate";
                fg.interpolate(slot.t, nullptr);
                interpSum += fg.stats().interpMs;
                ++interpCount;
                overlay.draw(fg.outputSRV());
            } else {
                overlay.draw(fg.newestFrameSRV());
            }
            phase = "overlay.draw / bekleme";
            // Extrapolating, the slots after the real frame only predict ahead of it: when the next real frame comes
            // in meanwhile, it is shown at once and the rest of the prediction is dropped. Waiting for the queue to
            // drain held it back by up to a game frame (The Last of Us, uneven 30-40 FPS: 10.9-15.6 ms p90 to the
            // display).
            const double left = slot.time - nowSeconds();
            if (generated && extrapolating && left > 0.003) {
                phase = "capture.acquire (tahmin sırasında)";
                const double w0 = nowSeconds();
                if (capture.acquire(pendingFrame, static_cast<int>((left - 0.002) * 1000.0))) {
                    havePending = true;
                    break;
                }
                waited += nowSeconds() - w0;
            }
            const double w0 = nowSeconds();
            waitUntil(slot.time, stop);
            waited += nowSeconds() - w0;
            slotsVisible = slotsVisible || overlay.visible();
            presentFrame(overlay.visible(), generated ? -1.0 : arrival);
            slotWork += std::max(0.0, nowSeconds() - slotStart - waited);
            ++slotsDone;
        }
        // What one output frame costs this loop (mostly Present, which waits behind the game's GPU work when the GPU is
        // full). Target-FPS mode keeps the presents of a real frame within its interval; hidden presents cost nothing
        // and are not measured.
        if (slotsDone > 0 && slotsVisible) {
            const double per = slotWork / slotsDone;
            slotCostEma = slotCostEma <= 0.0 ? per : slotCostEma + (per - slotCostEma) * 0.2;
            if (adaptive) pacer.setPresentCost(slotCostEma);
        }

        phase = "istatistik";
        const double t = nowSeconds();
        std::lock_guard<std::mutex> lk(mutex);
        stats.running = true;
        stats.status = overlay.visible() ? "çalışıyor" : "oyun önde değil (overlay gizli)";
        stats.width = fgW;
        stats.height = fgH;
        if (sample) {
            lastMotionMs = fg.stats().motionMs;
            lastInterpMs = interpCount > 0 ? interpSum / interpCount : lastInterpMs;
        } else if (!syncTiming && fg.stats().gpuTimes) {
            lastMotionMs = fg.stats().motionMs;  // timestamp results of a recent frame
            lastInterpMs = fg.stats().interpMs;
        }
        stats.motionMs = lastMotionMs;
        stats.interpMs = lastInterpMs;
        // Averaged over the 1 s statistics window like the other numbers: published per frame it jumped on every
        // read (the GUI showed a new value at each redraw, e.g. while the mouse moved over it).
        queueLatSum += pacer.queueLatency() * 1000.0;
        ++queueLatCount;
        stats.sceneChange = fg.stats().sceneChange;
        stats.sceneCuts += fg.stats().sceneChange ? 1 : 0;
        stats.realFrames += 1;
        stats.generatedFrames += static_cast<uint64_t>(interpCount);
        stats.droppedCaptures += static_cast<uint64_t>(frame.dropped);
        stats.overlayVisible = overlay.visible();
        if (t - windowStart >= 1.0) {
            stats.captureFps = windowCaptures / (t - windowStart);
            stats.outputFps = windowPresents / (t - windowStart);
            phase = "displayRefreshHz";
            stats.refreshHz = displayRefreshHz(target);
            if (adaptive && stats.refreshHz != refreshNow) {
                refreshNow = stats.refreshHz;  // monitor / refresh rate changed
                pacer.setTarget(targetRate(refreshNow), std::max(1.0, cfg.maxRatio));
            }
            stats.targetFps = adaptive ? pacer.targetFps() : 0.0;
            stats.halfRate = halfRate;
            stats.ratio = pacer.effectiveRatio();
            stats.presentMs = presentCount ? presentSum / presentCount : 0.0;
            if (queueLatCount > 0) stats.latencyMs = queueLatSum / static_cast<double>(queueLatCount);
            queueLatSum = 0;
            queueLatCount = 0;
            if (adaptive && halfRateAllowed && stats.refreshHz > 1.0) {
                const double periodMs = 1000.0 / stats.refreshHz;
                if (!halfRate) {
                    // The symptom itself (many uneven presents) while Present takes a large part of the slot.
                    const double unevenShare = stats.outputFps > 1.0 ? stats.uneven / stats.outputFps : 0.0;
                    busyWindows = (unevenShare > 0.15 && stats.presentMs > 0.3 * periodMs) ? busyWindows + 1 : 0;
                    if (busyWindows >= 2) {
                        halfRate = true;
                        idleWindows = 0;
                        pacer.setTarget(targetRate(refreshNow), std::max(1.0, cfg.maxRatio));
                    }
                } else {
                    // At half rate Present has twice the slot: come back when it is cheap again (idle GPU: ~0.4 ms).
                    idleWindows = stats.presentMs < 0.2 * periodMs ? idleWindows + 1 : 0;
                    if (idleWindows >= 5) {
                        halfRate = false;
                        busyWindows = 0;
                        pacer.setTarget(targetRate(refreshNow), std::max(1.0, cfg.maxRatio));
                    }
                }
            }
            // Hidden overlay: nothing reached the screen, so there is no display latency (it used to stay frozen at its
            // last value, 166.9 ms for 10 s after an alt-tab).
            if (dispLatCount > 0) stats.displayLatencyMs = dispLatSum / dispLatCount;
            else if (windowPresents == 0) stats.displayLatencyMs = 0.0;
            dispLatSum = 0;
            dispLatCount = 0;
            stats.acquireMs = acquireCount ? acquireSum / acquireCount : 0.0;
            stats.pushMs = pushCount ? pushSum / pushCount : 0.0;
            stats.captureAgeMs = captureAgeCount ? captureAgeSum / captureAgeCount : 0.0;
            captureAgeSum = 0;
            captureAgeCount = 0;
            countUneven(windowIntervals, stats);
            windowIntervals.clear();
            const double expectedOut =
                adaptive ? std::min(pacer.targetFps(), stats.captureFps * cfg.maxRatio) : stats.captureFps * m;
            // The "Sunum ... ms" advice: once per session, after the symptom held for 3 s (start-up seconds read low and
            // gave a different suggested cap every second, 30-70 FPS in one run), then kept word for word.
            captureFpsEma = captureFpsEma <= 0.0 ? stats.captureFps : captureFpsEma + (stats.captureFps - captureFpsEma) * 0.2;
            {
                std::string w = diagnose(stats, expectedOut);
                presentWarnWindows = w.empty() ? 0 : presentWarnWindows + 1;
                if (presentWarning.empty() && presentWarnWindows >= 3) {
                    const int cap = std::max(30, static_cast<int>(captureFpsEma * 0.85 / 5.0) * 5);
                    presentWarning = diagnose(stats, expectedOut, cap);
                }
                stats.warning = presentWarning;
            }
            // Interpolation waits for the next real frame, so its latency grows with the game's frame interval: The
            // Last of Us Part I at 33 FPS gave 44-51 ms with "Ekrana uyarla" + Düşük, 7.5-9.7 ms with Ultra.
            const double shownLatency = std::max(stats.displayLatencyMs, stats.latencyMs);  // display stats can be missing
            if (latencyBudget && stats.captureFps > 1.0) {
                if (stats.displayLatencyMs > 0.0)
                    displayOverheadMs += (std::max(0.0, stats.displayLatencyMs - stats.latencyMs) - displayOverheadMs) * 0.3;
                // What interpolation would cost now: the hold plus ~1 ms of work plus the way to the display.
                const double interpLatency =
                    (1.0 - 1.0 / std::max(1.0, stats.ratio)) * 1000.0 / stats.captureFps + 1.0 + displayOverheadMs;
                if (!budgetExtrapolate) {
                    slowWindows = (shownLatency > kLatencyBudgetMs || interpLatency > kLatencyBudgetMs) ? slowWindows + 1 : 0;
                    if (slowWindows >= 2) {
                        budgetExtrapolate = true;
                        extrapolating = !fastMotion;
                        pacer.setExtrapolate(extrapolating);
                        fastWindows = 0;
                    }
                } else {
                    fastWindows = interpLatency < 0.8 * kLatencyBudgetMs ? fastWindows + 1 : 0;
                    if (fastWindows >= 5) {
                        budgetExtrapolate = false;
                        extrapolating = false;
                        pacer.setExtrapolate(false);
                        slowWindows = 0;
                    }
                }
            }
            stats.extrapolating = extrapolating;
            stats.fastMotion = fastMotion && budgetExtrapolate;
            stats.motionPx = motionShare * 100.0;
            stats.motionKnown = motionGuard;
            stats.resyncs = pacer.resyncs();
            stats.minimized = false;
            if (stats.warning.empty() && cfg.latency != LatencyMode::Ultra && cfg.latency != LatencyMode::Auto &&
                !latencyBudget &&
                shownLatency > 30.0) {
                char b[256];
                std::snprintf(b, sizeof(b),
                              "Gecikme yüksek (ekrana %.0f ms, oyun %.0f FPS): Ayarlar > Gecikme: Ultra (tahmin) ~5-10 ms "
                              "verir, ama hızlı harekette ve tekrarlayan desenlerde görüntüyü bozabilir",
                              shownLatency, stats.captureFps);
                stats.warning = b;
            }
            if (stats.warning.empty()) stats.warning = captureNote;
            stats.flowLevel = flowLevel;
            phase = "processVideoMemoryUsage";
            stats.vramMb = static_cast<double>(processVideoMemoryUsage()) / (1024.0 * 1024.0);
            phase = "istatistik";
            stats.autoFlow = autoFlow;
            stats.powerSaver = cfg.powerSaver;
            stats.integratedGpu = integratedGpu;
            stats.vblankLocked = vblankOk && pacer.displayPeriod() > 0;
            stats.displayDrops = pacer.droppedByDisplay();
            stats.displayPeriodMs = pacer.displayPeriod() * 1000.0;
            if (autoFlow && lastMotionMs > 0 && stats.captureFps > 1 && t - lastFlowChange > 3.0) {
                const double work = lastMotionMs + lastInterpMs * std::max(0.0, stats.ratio - 1.0);
                pendingFlow = autoFlowStep(work, 1000.0 / stats.captureFps, cfg.powerSaver, flowLevel, finestAllowed);
            }
            {
                CounterValues cv;
                cv.multiplier = adaptive ? 0 : m;
                cv.realFps = std::round(stats.captureFps);
                cv.outputFps = std::round(stats.outputFps);
                cv.latencyMs = std::round(stats.latencyMs * 10.0) / 10.0;
                cv.ratio = std::round(stats.ratio * 100.0) / 100.0;
                cv.gpuMs = std::round((stats.motionMs + stats.interpMs * std::max(0.0, stats.ratio - 1.0)) * 10.0) / 10.0;
                overlay.setCounter(cv, counterVisible);
            }
            presentSum = acquireSum = pushSum = 0;
            presentCount = acquireCount = pushCount = 0;
            windowStart = t;
            windowCaptures = windowPresents = windowHidden = 0;
        }
    }
    phase = "overlay.destroy";
    overlay.destroy();
    phase = "capture.stop";
    capture.stop();
    phase = "cihaz kapatılıyor";  // D3D11 device, capture and vblank objects go out of scope next
    return restart;
}

LiveSession::LiveSession() : impl_(std::make_unique<Impl>()) {}
LiveSession::~LiveSession() { stop(3000); }

bool LiveSession::start(const LiveConfig& cfg, std::string* error) {
    stop(3000);
    if (!liveModeSupported(error)) return false;
    if (!IsWindow(reinterpret_cast<HWND>(cfg.hwnd))) {
        if (error) *error = "geçersiz pencere";
        return false;
    }
    // One session per window, also across processes: two sessions on The Last of Us fought over the presents
    // (4-7.6 s latency) and neither stopped within 3 s. The mutex lives as long as this session.
    {
        char name[96];
        std::snprintf(name, sizeof(name), "Local\\GarlyFG.OyunModu.%llX",
                      static_cast<unsigned long long>(cfg.hwnd));
        HANDLE m = CreateMutexA(nullptr, FALSE, name);
        if (m && GetLastError() == ERROR_ALREADY_EXISTS) {
            CloseHandle(m);
            if (error) *error = "bu pencerede zaten bir GarlyFG oyun modu çalışıyor (başka bir GarlyFG penceresinde ya da "
                                "garlyfg-cli'de); önce onu durdurun";
            return false;
        }
        windowLock_ = m;
    }
    impl_->cfg = cfg;
    impl_->stop = false;
    impl_->counterVisible = cfg.showCounter;
    {
        std::lock_guard<std::mutex> lk(impl_->mutex);
        impl_->stats = LiveStats{};
        impl_->stats.running = true;
        impl_->stats.status = "başlatılıyor";
    }
    impl_->running = true;
    // The thread works on its own Impl: stop() may abandon it and give this session a fresh Impl, which the
    // finishing thread must not touch.
    Impl* im = impl_.get();
    im->thread = std::thread([im] {
        im->run();
        std::lock_guard<std::mutex> lk(im->mutex);
        im->stats.running = false;
        im->running = false;
    });
    return true;
}

bool LiveSession::stop(int timeoutMs) {
    if (windowLock_) {
        CloseHandle(static_cast<HANDLE>(windowLock_));
        windowLock_ = nullptr;
    }
    if (!impl_) return true;
    impl_->stop = true;
    if (impl_->thread.joinable()) {
        if (timeoutMs >= 0) {
            const double until = nowSeconds() + timeoutMs / 1000.0;
            while (impl_->running && nowSeconds() < until) std::this_thread::sleep_for(std::chrono::milliseconds(10));
            if (impl_->running) {
                // The session thread is stuck inside a system call (it checks `stop` between steps): leave it
                // behind with its own state instead of freezing the caller, and start the next session fresh.
                stuckIn_ = impl_->phase.load();
                stuckStack_ = threadModuleStack(static_cast<HANDLE>(impl_->thread.native_handle()));
                impl_->thread.detach();
                (void)impl_.release();  // intentionally leaked: the abandoned thread still uses it
                D3D11Interpolator::dropSharedDevices();  // it may still use the shared device's context
                impl_ = std::make_unique<Impl>();
                return false;
            }
        }
        impl_->thread.join();
    }
    impl_->running = false;
    return true;
}

bool LiveSession::running() const { return impl_ && impl_->running.load(); }

void LiveSession::setCounterVisible(bool visible) { impl_->counterVisible = visible; }

void LiveSession::setCounterStyle(const CounterStyle& style) {
    {
        std::lock_guard<std::mutex> lk(impl_->styleMutex);
        impl_->counterStyle = style;
    }
    impl_->styleChanged = true;  // picked up by the session thread at its next present
}

void prewarmLiveDevice(int adapterIndex) { D3D11Interpolator::prewarmSharedDevice(adapterIndex); }

LiveStats LiveSession::stats() const {
    LiveStats s;
    {
        std::lock_guard<std::mutex> lk(impl_->mutex);
        s = impl_->stats;
    }
    // A start-up step that does not finish: creating the D3D11 device waited 9 s and more inside NVIDIA's capture
    // hook (nvspcap64.dll, the NVIDIA App / ShadowPlay in-game overlay) while a game kept the GPU busy - the
    // "başlatılıyor" hang seen with Red Dead Redemption 2, reproduced with fg_testwindow's GPU load.
    const double since = impl_->stepSince.load();
    if (s.realFrames == 0 && s.error.empty() && since > 0.0 && nowSeconds() - since > 4.0 && s.warning.empty()) {
        char b[400];
        if (GetModuleHandleW(L"nvspcap64.dll"))
            std::snprintf(b, sizeof(b),
                          "Başlatma bekliyor (\"%s\" adımında %.0f sn): NVIDIA uygulama içi kaplaması (NVIDIA App / "
                          "ShadowPlay) grafik cihazının açılmasını bekletiyor. Bekleyin ya da NVIDIA App > Ayarlar > "
                          "Uygulama içi kaplama'yı kapatın.",
                          s.status.c_str(), nowSeconds() - since);
        else
            std::snprintf(b, sizeof(b),
                          "Başlatma bekliyor (\"%s\" adımında %.0f sn): ekran kartı sürücüsü ya da bir kaplama "
                          "yazılımı yanıt vermiyor olabilir.",
                          s.status.c_str(), nowSeconds() - since);
        s.warning = b;
    }
    return s;
}

}  // namespace gfg

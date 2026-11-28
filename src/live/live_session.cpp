#include "garlyfg/live.hpp"

#include <windows.h>
#include <dxgi1_6.h>
#include <dwmapi.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <mutex>
#include <thread>

#include "d3d11/d3d11_interpolator.hpp"
#include "garlyfg/frame_pacer.hpp"
#include "garlyfg/timer.hpp"
#include "live/overlay_presenter.hpp"
#include "live/dxgi_capture.hpp"
#include "live/vblank_tracker.hpp"
#include "live/wgc_capture.hpp"

namespace gfg {

namespace {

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

// Refresh rate of the monitor that shows `window` (multi-monitor setups mix e.g. 200 Hz and 75 Hz).
double displayRefreshHz(HWND window) {
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &mi)) {
        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1)
            return static_cast<double>(dm.dmDisplayFrequency);
    }
    DWM_TIMING_INFO info{};
    info.cbSize = sizeof(info);
    if (SUCCEEDED(DwmGetCompositionTimingInfo(nullptr, &info)) && info.rateRefresh.uiDenominator != 0)
        return static_cast<double>(info.rateRefresh.uiNumerator) / info.rateRefresh.uiDenominator;
    return 0.0;
}

std::string windowTitle(HWND w) {
    wchar_t buf[256];
    GetWindowTextW(w, buf, 256);
    const int n = WideCharToMultiByte(CP_UTF8, 0, buf, -1, nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(std::max(0, n - 1)), '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, buf, -1, s.data(), n, nullptr, nullptr);
    return s;
}

// Windows "Hardware-accelerated GPU scheduling" for the adapter: -1 unknown, 0 off, 1 on.
// Asked from the kernel graphics driver (D3DKMT, WDDM 2.7 caps) for the adapter LUID, loaded at run time from gdi32.
int queryHags(LUID luid) {
    struct OpenFromLuid { LUID luid; UINT hAdapter; };
    struct QueryInfo { UINT hAdapter; int type; void* data; UINT size; };
    struct Close { UINT hAdapter; };
    using OpenFn = LONG(APIENTRY*)(OpenFromLuid*);
    using QueryFn = LONG(APIENTRY*)(const QueryInfo*);
    using CloseFn = LONG(APIENTRY*)(const Close*);
    HMODULE gdi = GetModuleHandleW(L"gdi32.dll");
    if (!gdi) gdi = LoadLibraryW(L"gdi32.dll");
    if (!gdi) return -1;
    auto open = reinterpret_cast<OpenFn>(GetProcAddress(gdi, "D3DKMTOpenAdapterFromLuid"));
    auto query = reinterpret_cast<QueryFn>(GetProcAddress(gdi, "D3DKMTQueryAdapterInfo"));
    auto close = reinterpret_cast<CloseFn>(GetProcAddress(gdi, "D3DKMTCloseAdapter"));
    if (!open || !query || !close) return -1;
    OpenFromLuid o{luid, 0};
    if (open(&o) < 0) return -1;
    UINT caps = 0;
    const QueryInfo q{o.hAdapter, 70 /* KMTQAITYPE_WDDM_2_7_CAPS */, &caps, sizeof(caps)};
    const LONG st = query(&q);
    const Close c{o.hAdapter};
    close(&c);
    if (st < 0) return -1;
    return (caps & 2u) ? 1 : 0;  // bit 1: HwSchEnabled
}

// Is the monitor in HDR mode (Windows "Use HDR": ST 2084 / BT.2020 output)?
bool monitorIsHdr(HMONITOR mon) {
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return false;
    Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
    for (UINT a = 0; factory->EnumAdapters1(a, &adapter) != DXGI_ERROR_NOT_FOUND; ++a) {
        Microsoft::WRL::ComPtr<IDXGIOutput> out;
        for (UINT o = 0; adapter->EnumOutputs(o, &out) != DXGI_ERROR_NOT_FOUND; ++o) {
            Microsoft::WRL::ComPtr<IDXGIOutput6> o6;
            DXGI_OUTPUT_DESC1 d{};
            if (SUCCEEDED(out.As(&o6)) && SUCCEEDED(o6->GetDesc1(&d)) && d.Monitor == mon)
                return d.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
        }
    }
    return false;
}

// Name and LUID of the adapter that drives the monitor (dual GPU, Phase 15).
bool displayAdapter(HMONITOR mon, std::string& name, LUID& luid) {
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return false;
    Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
    for (UINT a = 0; factory->EnumAdapters1(a, &adapter) != DXGI_ERROR_NOT_FOUND; ++a) {
        Microsoft::WRL::ComPtr<IDXGIOutput> out;
        for (UINT o = 0; adapter->EnumOutputs(o, &out) != DXGI_ERROR_NOT_FOUND; ++o) {
            DXGI_OUTPUT_DESC od{};
            if (SUCCEEDED(out->GetDesc(&od)) && od.Monitor == mon) {
                DXGI_ADAPTER_DESC1 ad{};
                adapter->GetDesc1(&ad);
                char buf[256];
                const int n = WideCharToMultiByte(CP_UTF8, 0, ad.Description, -1, buf, sizeof(buf), nullptr, nullptr);
                name.assign(buf, n > 0 ? static_cast<size_t>(n - 1) : 0);
                luid = ad.AdapterLuid;
                return true;
            }
        }
    }
    return false;
}

// One of the two capture backends (Phase 12).
struct CaptureAny {
    live::WgcCapture wgc;
    live::DxgiCapture dxgi;
    bool useDxgi = false;
    bool acquire(live::WgcCapture::Frame& f, int timeoutMs) { return useDxgi ? dxgi.acquire(f, timeoutMs) : wgc.acquire(f, timeoutMs); }
    void release() { if (!useDxgi) wgc.release(); }
    bool closed() const { return useDxgi ? dxgi.closed() : wgc.closed(); }
    void stop() { wgc.stop(); dxgi.stop(); }
};

// Explains the most common reasons why the output rate falls short of the expected rate.
std::string diagnose(const LiveStats& s, double expectedOut) {
    if (s.outputFps <= 1.0 || s.captureFps <= 1.0) return {};
    const double frameMs = 1000.0 / s.outputFps;
    // Present() itself eats most of each output frame: the driver throttles our (background) window.
    // Measured on NVIDIA: "Background Application Max Frame Rate" pins Present to its limit while the
    // game, not the overlay, owns the foreground.
    if (s.presentMs > 0.6 * frameMs && s.outputFps < expectedOut * 0.9) {
        char b[256];
        std::snprintf(b, sizeof(b),
                      "Sunum sürücü tarafından ~%.0f FPS'e kısılıyor. NVIDIA: Denetim Masası > 3B ayarlarını yönet > "
                      "'Arka Plan Uygulaması Maks. Kare Hızı' = Kapalı",
                      s.outputFps);
        return b;
    }
    if (s.refreshHz > 1.0 && expectedOut > s.refreshHz * 1.05) {
        char b[192];
        std::snprintf(b, sizeof(b),
                      "Hedef çıkış (%.0f FPS) ekran yenilemesinden (%.0f Hz) yüksek: çarpanı düşürün veya "
                      "'Ekrana uyarla' seçin",
                      expectedOut, s.refreshHz);
        return b;
    }
    return {};
}

}  // namespace

SystemHints querySystemHints() {
    SystemHints h;
    const HMONITOR primary = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    LUID luid{};
    if (displayAdapter(primary, h.displayGpu, luid)) h.hags = queryHags(luid);
    h.nvidia = h.displayGpu.find("NVIDIA") != std::string::npos;
    h.hdr = monitorIsHdr(primary);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(primary, &mi)) {
        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm)) h.refreshHz = dm.dmDisplayFrequency;
    }
    return h;
}

const char* toString(LatencyMode m) {
    switch (m) {
        case LatencyMode::Low: return "düşük";
        case LatencyMode::Balanced: return "dengeli";
        case LatencyMode::Smooth: return "pürüzsüz";
        case LatencyMode::Ultra: return "ultra";
    }
    return "?";
}

double latencyBias(LatencyMode m) {
    switch (m) {
        case LatencyMode::Low: return 0.5;
        case LatencyMode::Balanced: return 0.12;
        case LatencyMode::Smooth: return 0.02;
        case LatencyMode::Ultra: return 0.5;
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

struct LiveSession::Impl {
    LiveConfig cfg;
    std::thread thread;
    std::atomic<bool> stop{false};
    std::atomic<bool> running{false};
    mutable std::mutex mutex;
    LiveStats stats;

    void setStatus(const std::string& s) {
        std::lock_guard<std::mutex> lk(mutex);
        stats.status = s;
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

    FGSettings s = cfg.settings;
    s.backend = BackendType::D3D11;
    // Async: stages are queued without waiting for the GPU (lower latency under heavy game load);
    // every 30th real frame is measured synchronously for the statistics.
    s.gpuTiming = !cfg.asyncGpu;
    s.multiplier = std::clamp(s.multiplier, kMinMultiplier, kMaxMultiplier);
    const int m = s.multiplier;
    // Flow scale: fixed, or (flowLevel < 0) start at the preset's level and adapt to the GPU budget.
    const bool autoFlow = cfg.settings.flowLevel < 0;
    const int finestAllowed = autoFlow ? presetFlowLevel(s.quality) : cfg.settings.flowLevel;
    int flowLevel = finestAllowed;
    int pendingFlow = -1;          // level to switch to at the top of the next iteration
    double lastFlowChange = nowSeconds();
    s.flowLevel = flowLevel;

    D3D11Interpolator fg;
    const bool hdr = cfg.hdr > 0 || (cfg.hdr < 0 && monitorIsHdr(MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST)));
    fg.setColorFormat(hdr ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_B8G8R8A8_UNORM);
    const RECT bounds = live::visibleWindowBounds(target);
    int fgW = std::max(16, static_cast<int>(bounds.right - bounds.left));
    int fgH = std::max(16, static_cast<int>(bounds.bottom - bounds.top));
    std::string err;
    if (!fg.initialize(fgW, fgH, s, &err)) {
        fail(err);
        return Restart::None;
    }
    // The game saturates the GPU; ask the scheduler to run our (short) compute work first.
    // Positive values may require privileges, so try from high to low.
    int gpuPriority = 0;
    {
        Microsoft::WRL::ComPtr<IDXGIDevice1> dxgi;
        if (SUCCEEDED(fg.device()->QueryInterface(IID_PPV_ARGS(&dxgi)))) {
            // Never let the CPU queue more than one frame ahead of the GPU: queued frames are latency.
            dxgi->SetMaximumFrameLatency(1);
            for (int p = 7; p > 0; --p) {
                if (SUCCEEDED(dxgi->SetGPUThreadPriority(p))) {
                    gpuPriority = p;
                    break;
                }
            }
        }
    }
    {
        std::lock_guard<std::mutex> lk(mutex);
        stats.device = fg.deviceName();
        {
            std::string dname;
            LUID dl{};
            Microsoft::WRL::ComPtr<IDXGIDevice> dd;
            Microsoft::WRL::ComPtr<IDXGIAdapter> fa;
            DXGI_ADAPTER_DESC fdesc{};
            if (displayAdapter(MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST), dname, dl) &&
                SUCCEEDED(fg.device()->QueryInterface(IID_PPV_ARGS(&dd))) && SUCCEEDED(dd->GetAdapter(&fa)) &&
                SUCCEEDED(fa->GetDesc(&fdesc))) {
                stats.displayGpu = dname;
                stats.crossAdapter = fdesc.AdapterLuid.LowPart != dl.LowPart || fdesc.AdapterLuid.HighPart != dl.HighPart;
                stats.hags = queryHags(dl);  // HAGS matters on the GPU that drives the monitor
            } else if (fa) {
                stats.hags = queryHags(fdesc.AdapterLuid);
            }
        }
        stats.gpuPriority = gpuPriority;
    }

    CaptureAny capture;
    {
        std::string werr, derr;
        bool ok = false;
        if (cfg.captureApi == 2) {
            ok = capture.useDxgi = capture.dxgi.start(fg.device(), target, &derr, hdr);
            if (!ok) ok = capture.wgc.start(fg.device(), target, &werr, 2, hdr);  // fallback
        } else {
            ok = capture.wgc.start(fg.device(), target, &werr, 2, hdr);
            if (!ok && cfg.captureApi == 0) ok = capture.useDxgi = capture.dxgi.start(fg.device(), target, &derr, hdr);
        }
        if (!ok) {
            fail(!werr.empty() ? werr : derr);
            return Restart::None;
        }
        std::lock_guard<std::mutex> lk(mutex);
        stats.captureApi = capture.useDxgi ? "DXGI" : "WGC";
        stats.hdr = hdr;
        if (cfg.captureApi == 2 && !capture.useDxgi) stats.warning = "DXGI çoğaltma kullanılamadı (" + derr + "), WGC kullanılıyor";
    }
    live::OverlayPresenter overlay;
    if (!overlay.create(fg.device(), &err, hdr)) {
        fail(err);
        return Restart::None;
    }
    // Duplication sees the whole monitor: without this GarlyFG would capture (and interpolate) its own output.
    if (capture.useDxgi && !overlay.setExcludeFromCapture(true)) {
        fail("overlay yakalamadan hariç tutulamadı (Windows 10 2004+ gerekir); DXGI kipi kullanılamaz");
        return Restart::None;
    }
    setStatus("ilk kare bekleniyor");
    const bool adaptive = cfg.targetFps != 0.0;
    overlay.setHud(adaptive ? std::string() : std::to_string(m) + "x", cfg.showCounter);

    FramePacer pacer(m, latencyBias(cfg.latency));
    pacer.setExtrapolate(cfg.latency == LatencyMode::Ultra);
    // Target-FPS mode: the output follows the display refresh (or a fixed rate) with a fractional multiplier.
    auto targetRate = [&](double refreshHz) {
        if (cfg.targetFps > 0) return cfg.targetFps;
        return refreshHz > 1.0 ? refreshHz : 60.0;
    };
    double refreshNow = stats.refreshHz;
    if (adaptive) pacer.setTarget(targetRate(refreshNow), std::max(1.0, cfg.maxRatio));
    // Refresh-locked pacing: costs ~one margin of latency, removes present-jitter judder; automatic mode
    // keeps it off for the Low latency mode.
    // Measured (Oturum 4): waiting for the refresh boundary delays the loop and costs capture frames
    // (3x/60: 145.6 vs 162.0 FPS), so it is opt-in only (--vblank on) until the loop is decoupled.
    const bool wantVblank = cfg.vblankLock > 0;
    live::VblankTracker vblank;
    const bool vblankOk = wantVblank && vblank.start(MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST));
    uint64_t pairIndex = 0;
    double lastMotionMs = 0, lastInterpMs = 0;
    double lastSampleTime = 0;
    std::vector<PresentSlot> slots;
    bool haveFrame = false;
    double windowStart = nowSeconds();
    uint64_t windowCaptures = 0, windowPresents = 0;

    double presentSum = 0, acquireSum = 0;
    uint64_t presentCount = 0, acquireCount = 0;
    double dispLatSum = 0;
    int dispLatCount = 0;
    // Output frame intervals for the overlay frame-time graph (Phase 18).
    float graphRing[32] = {};
    int graphN = 0, graphHead = 0;
    double lastPresentAt = 0.0, lastGraphPush = 0.0;
    auto presentFrame = [&](bool visible, double tag = -1.0) {
        const double pnow = nowSeconds();
        if (lastPresentAt > 0.0) {
            graphRing[graphHead] = static_cast<float>((pnow - lastPresentAt) * 1000.0);
            graphHead = (graphHead + 1) % 32;
            graphN = std::min(graphN + 1, 32);
        }
        lastPresentAt = pnow;
        if (cfg.showCounter && pnow - lastGraphPush > 0.25 && graphN > 0) {
            float ordered[32];
            for (int k = 0; k < graphN; ++k) ordered[k] = graphRing[(graphHead - graphN + k + 64) % 32];
            const double outRate = stats.outputFps > 1.0 ? stats.outputFps : 60.0;
            overlay.setGraph(ordered, graphN, static_cast<float>(1000.0 / outRate));
            lastGraphPush = pnow;
        }
        Timer pt;
        if (visible) {
            overlay.present(tag);
            overlay.pollDisplayLatency(dispLatSum, dispLatCount);
        }
        presentSum += pt.ms();
        ++presentCount;
        ++windowPresents;
    };

    Restart restart = Restart::None;
    const HMONITOR startMonitor = MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST);
    const double sessionStart = nowSeconds();
    double lastHealthCheck = sessionStart;
    const char* simEnv = std::getenv("GARLYFG_TEST_DEVICE_LOSS");
    const double simAfter = simulateLoss && simEnv ? std::atof(simEnv) : 0.0;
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
        overlay.pumpMessages();
        if (!IsWindow(target) || capture.closed()) {
            setStatus("hedef pencere kapandı");
            break;
        }
        const bool visible = haveFrame && (cfg.alwaysShow || GetForegroundWindow() == target);
        overlay.track(target, visible);

        live::WgcCapture::Frame frame;
        Timer acq;
        const bool got = capture.acquire(frame, 50);
        if (got) {
            acquireSum += acq.ms();
            ++acquireCount;
        }
        if (!got) {
            // No new content (game paused / static): keep the last presented frame.
            const double now = nowSeconds();
            if (now - windowStart >= 1.0) {
                std::lock_guard<std::mutex> lk(mutex);
                stats.captureFps = windowCaptures / (now - windowStart);
                stats.outputFps = windowPresents / (now - windowStart);
                stats.overlayVisible = overlay.visible();
                windowStart = now;
                windowCaptures = windowPresents = 0;
            }
            continue;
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

        // Sample exact GPU timings every 30th frame; run asynchronously otherwise.
        // ...and at least once per second, so auto flow scale reacts quickly even at low frame rates.
        const bool sample = !cfg.asyncGpu || (pairIndex++ % 30) == 0 || nowSeconds() - lastSampleTime > 1.0;
        if (sample) lastSampleTime = nowSeconds();
        fg.setGpuTiming(sample);
        Timer proc;
        fg.pushTexture(frame.texture.Get());
        const double processing = proc.seconds();
        capture.release();
        haveFrame = true;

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
        for (const PresentSlot& slot : slots) {
            if (stop) break;
            const bool generated = std::fabs(slot.t - 1.0f) > 0.001f;  // t = 1: the real frame
            if (generated) {
                fg.interpolate(slot.t, nullptr);
                interpSum += fg.stats().interpMs;
                ++interpCount;
                overlay.draw(fg.outputSRV());
            } else {
                overlay.draw(fg.newestFrameSRV());
            }
            waitUntil(slot.time, stop);
            presentFrame(overlay.visible(), generated ? -1.0 : arrival);
        }

        const double t = nowSeconds();
        std::lock_guard<std::mutex> lk(mutex);
        stats.running = true;
        stats.status = overlay.visible() ? "çalışıyor" : "oyun önde değil (overlay gizli)";
        stats.width = fgW;
        stats.height = fgH;
        if (sample) {
            lastMotionMs = fg.stats().motionMs;
            lastInterpMs = interpCount > 0 ? interpSum / interpCount : lastInterpMs;
        }
        stats.motionMs = lastMotionMs;
        stats.interpMs = lastInterpMs;
        stats.latencyMs = pacer.queueLatency() * 1000.0;
        stats.sceneChange = fg.stats().sceneChange;
        stats.sceneCuts += fg.stats().sceneChange ? 1 : 0;
        stats.realFrames += 1;
        stats.generatedFrames += static_cast<uint64_t>(interpCount);
        stats.droppedCaptures += static_cast<uint64_t>(frame.dropped);
        stats.overlayVisible = overlay.visible();
        if (t - windowStart >= 1.0) {
            stats.captureFps = windowCaptures / (t - windowStart);
            stats.outputFps = windowPresents / (t - windowStart);
            stats.refreshHz = displayRefreshHz(target);
            if (adaptive && stats.refreshHz != refreshNow) {
                refreshNow = stats.refreshHz;  // monitor / refresh rate changed
                pacer.setTarget(targetRate(refreshNow), std::max(1.0, cfg.maxRatio));
            }
            stats.targetFps = adaptive ? pacer.targetFps() : 0.0;
            stats.ratio = pacer.effectiveRatio();
            stats.presentMs = presentCount ? presentSum / presentCount : 0.0;
            if (dispLatCount > 0) stats.displayLatencyMs = dispLatSum / dispLatCount;
            dispLatSum = 0;
            dispLatCount = 0;
            stats.acquireMs = acquireCount ? acquireSum / acquireCount : 0.0;
            const double expectedOut =
                adaptive ? std::min(pacer.targetFps(), stats.captureFps * cfg.maxRatio) : stats.captureFps * m;
            stats.warning = diagnose(stats, expectedOut);
            stats.flowLevel = flowLevel;
            stats.autoFlow = autoFlow;
            stats.vblankLocked = vblankOk && pacer.displayPeriod() > 0;
            stats.displayDrops = pacer.droppedByDisplay();
            if (autoFlow && lastMotionMs > 0 && stats.captureFps > 1 && t - lastFlowChange > 3.0) {
                // Keep GarlyFG's GPU work under ~80 % of the game's frame interval; climb back when there
                // is plenty of room (hysteresis + 3 s cooldown avoid oscillation).
                const double budget = 1000.0 / stats.captureFps;
                const double work = lastMotionMs + lastInterpMs * std::max(0.0, stats.ratio - 1.0);
                if (work > 0.8 * budget && flowLevel < 3) pendingFlow = flowLevel + 1;
                else if (work < 0.35 * budget && flowLevel > finestAllowed) pendingFlow = flowLevel - 1;
            }
            overlay.setHud((adaptive ? std::string() : std::to_string(m) + "x ") + std::to_string(static_cast<int>(stats.captureFps + 0.5)) + ">" +
                               std::to_string(static_cast<int>(stats.outputFps + 0.5)) + " FPS",
                           cfg.showCounter);
            presentSum = acquireSum = 0;
            presentCount = acquireCount = 0;
            windowStart = t;
            windowCaptures = windowPresents = 0;
        }
    }
    overlay.destroy();
    capture.stop();
    return restart;
}

LiveSession::LiveSession() : impl_(std::make_unique<Impl>()) {}
LiveSession::~LiveSession() { stop(); }

bool LiveSession::start(const LiveConfig& cfg, std::string* error) {
    stop();
    if (!liveModeSupported(error)) return false;
    if (!IsWindow(reinterpret_cast<HWND>(cfg.hwnd))) {
        if (error) *error = "geçersiz pencere";
        return false;
    }
    impl_->cfg = cfg;
    impl_->stop = false;
    {
        std::lock_guard<std::mutex> lk(impl_->mutex);
        impl_->stats = LiveStats{};
        impl_->stats.running = true;
        impl_->stats.status = "başlatılıyor";
    }
    impl_->running = true;
    impl_->thread = std::thread([this] {
        impl_->run();
        std::lock_guard<std::mutex> lk(impl_->mutex);
        impl_->stats.running = false;
        impl_->running = false;
    });
    return true;
}

void LiveSession::stop() {
    if (!impl_) return;
    impl_->stop = true;
    if (impl_->thread.joinable()) impl_->thread.join();
    impl_->running = false;
}

bool LiveSession::running() const { return impl_ && impl_->running.load(); }

LiveStats LiveSession::stats() const {
    std::lock_guard<std::mutex> lk(impl_->mutex);
    return impl_->stats;
}

}  // namespace gfg

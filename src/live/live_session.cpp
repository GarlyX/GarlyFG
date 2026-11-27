#include "garlyfg/live.hpp"

#include <windows.h>
#include <dwmapi.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cmath>
#include <mutex>
#include <thread>

#include "d3d11/d3d11_interpolator.hpp"
#include "garlyfg/frame_pacer.hpp"
#include "garlyfg/timer.hpp"
#include "live/overlay_presenter.hpp"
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

double displayRefreshHz() {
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

// Explains the most common reasons why the output rate falls short of capture rate x multiplier.
std::string diagnose(const LiveStats& s, int multiplier) {
    if (s.outputFps <= 1.0 || s.captureFps <= 1.0) return {};
    const double frameMs = 1000.0 / s.outputFps;
    // Present() itself eats most of each output frame: the driver throttles our (background) window.
    // Measured on NVIDIA: "Background Application Max Frame Rate" pins Present to its limit while the
    // game, not the overlay, owns the foreground.
    if (s.presentMs > 0.6 * frameMs && s.outputFps < s.captureFps * multiplier * 0.9) {
        char b[256];
        std::snprintf(b, sizeof(b),
                      "Sunum sürücü tarafından ~%.0f FPS'e kısılıyor. NVIDIA: Denetim Masası > 3B ayarlarını yönet > "
                      "'Arka Plan Uygulaması Maks. Kare Hızı' = Kapalı",
                      s.outputFps);
        return b;
    }
    if (s.refreshHz > 1.0 && s.captureFps * multiplier > s.refreshHz * 1.05) {
        char b[160];
        std::snprintf(b, sizeof(b), "Hedef çıkış (%.0f FPS) ekran yenilemesinden (%.0f Hz) yüksek: çarpanı düşürün",
                      s.captureFps * multiplier, s.refreshHz);
        return b;
    }
    return {};
}

}  // namespace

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
    void run();
};

void LiveSession::Impl::run() {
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
        return;
    }
    {
        std::lock_guard<std::mutex> lk(mutex);
        stats.target = windowTitle(target);
        stats.refreshHz = displayRefreshHz();
    }

    FGSettings s = cfg.settings;
    s.backend = BackendType::D3D11;
    s.gpuTiming = true;  // we wait for presentation slots anyway; gives exact per-stage timings
    s.multiplier = std::clamp(s.multiplier, kMinMultiplier, kMaxMultiplier);
    const int m = s.multiplier;

    D3D11Interpolator fg;
    fg.setColorFormat(DXGI_FORMAT_B8G8R8A8_UNORM);
    const RECT bounds = live::visibleWindowBounds(target);
    int fgW = std::max(16, static_cast<int>(bounds.right - bounds.left));
    int fgH = std::max(16, static_cast<int>(bounds.bottom - bounds.top));
    std::string err;
    if (!fg.initialize(fgW, fgH, s, &err)) {
        fail(err);
        return;
    }
    {
        std::lock_guard<std::mutex> lk(mutex);
        stats.device = fg.deviceName();
    }

    live::WgcCapture capture;
    if (!capture.start(fg.device(), target, &err)) {
        fail(err);
        return;
    }
    live::OverlayPresenter overlay;
    if (!overlay.create(fg.device(), &err)) {
        fail(err);
        return;
    }
    setStatus("ilk kare bekleniyor");

    FramePacer pacer(m, cfg.latencyBias);
    std::vector<double> slots;
    bool haveFrame = false;
    double windowStart = nowSeconds();
    uint64_t windowCaptures = 0, windowPresents = 0;

    double presentSum = 0, acquireSum = 0;
    uint64_t presentCount = 0, acquireCount = 0;
    auto presentFrame = [&](bool visible) {
        Timer pt;
        if (visible) overlay.present();
        presentSum += pt.ms();
        ++presentCount;
        ++windowPresents;
    };

    while (!stop) {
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

        pacer.onRealFrame(arrival, processing, slots, frame.dropped + 1);
        double interpSum = 0;
        for (int k = 1; k <= m && !stop; ++k) {
            if (k < m) {
                fg.interpolate(static_cast<float>(k) / static_cast<float>(m), nullptr);
                interpSum += fg.stats().interpMs;
                overlay.draw(fg.outputSRV());
            } else {
                overlay.draw(fg.newestFrameSRV());
            }
            waitUntil(slots[static_cast<size_t>(k - 1)], stop);
            presentFrame(overlay.visible());
        }

        const double t = nowSeconds();
        std::lock_guard<std::mutex> lk(mutex);
        stats.running = true;
        stats.status = overlay.visible() ? "çalışıyor" : "oyun önde değil (overlay gizli)";
        stats.width = fgW;
        stats.height = fgH;
        stats.motionMs = fg.stats().motionMs;
        stats.interpMs = m > 1 ? interpSum / (m - 1) : 0.0;
        stats.latencyMs = pacer.queueLatency() * 1000.0;
        stats.sceneChange = fg.stats().sceneChange;
        stats.sceneCuts += fg.stats().sceneChange ? 1 : 0;
        stats.realFrames += 1;
        stats.generatedFrames += static_cast<uint64_t>(m - 1);
        stats.droppedCaptures += static_cast<uint64_t>(frame.dropped);
        stats.overlayVisible = overlay.visible();
        if (t - windowStart >= 1.0) {
            stats.captureFps = windowCaptures / (t - windowStart);
            stats.outputFps = windowPresents / (t - windowStart);
            stats.refreshHz = displayRefreshHz();
            stats.presentMs = presentCount ? presentSum / presentCount : 0.0;
            stats.acquireMs = acquireCount ? acquireSum / acquireCount : 0.0;
            stats.warning = diagnose(stats, m);
            presentSum = acquireSum = 0;
            presentCount = acquireCount = 0;
            windowStart = t;
            windowCaptures = windowPresents = 0;
        }
    }
    overlay.destroy();
    capture.stop();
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

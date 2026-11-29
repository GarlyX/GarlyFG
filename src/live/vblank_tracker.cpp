#include "live/vblank_tracker.hpp"

#include <algorithm>
#include <cmath>

#include "garlyfg/timer.hpp"

namespace gfg::live {

bool VblankTracker::start(HMONITOR monitor, double nominalHz) {
    stop();
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return false;
    Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
    for (UINT a = 0; !output_ && factory->EnumAdapters1(a, &adapter) != DXGI_ERROR_NOT_FOUND; ++a) {
        Microsoft::WRL::ComPtr<IDXGIOutput> out;
        for (UINT o = 0; adapter->EnumOutputs(o, &out) != DXGI_ERROR_NOT_FOUND; ++o) {
            DXGI_OUTPUT_DESC d{};
            out->GetDesc(&d);
            if (d.Monitor == monitor) {
                output_ = out;
                break;
            }
            out.Reset();
        }
        adapter.Reset();
    }
    if (!output_) return false;
    stop_ = false;
    const double nominal = nominalHz > 1.0 ? 1.0 / nominalHz : 0.0;
    period_ = nominal;
    thread_ = std::thread([this, nominal] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
        double prev = 0.0;
        while (!stop_) {
            if (FAILED(output_->WaitForVBlank())) {
                Sleep(5);
                continue;
            }
            const double t = nowSeconds();
            std::lock_guard<std::mutex> lk(mutex_);
            if (prev > 0.0) {
                const double dt = t - prev;
                // A missed vblank gives a gap of n periods. Taking the first gap as the period used to lock it at
                // twice the refresh when that gap was a miss (The Last of Us, GPU full, 200 Hz: 10.4 ms for ~9 s,
                // so vblank-locked 3x dropped every other generated frame); gaps are now divided by their count
                // and the result stays near the mode's refresh rate.
                if (period_ <= 0.0) {
                    period_ = dt;
                } else {
                    const double n = std::round(dt / period_);
                    if (n >= 1.0 && n <= 8.0 && std::abs(dt - n * period_) < 0.25 * period_)
                        period_ += (dt / n - period_) * 0.05;
                }
                if (nominal > 0.0) period_ = std::clamp(period_, nominal * 0.98, nominal * 1.02);
            }
            prev = t;
            last_ = t;
            ++samples_;
        }
    });
    return true;
}

void VblankTracker::stop() {
    stop_ = true;
    if (thread_.joinable()) thread_.join();
    output_.Reset();
    samples_ = 0;
    period_ = 0.0;
}

bool VblankTracker::get(double& period, double& lastVblank) const {
    std::lock_guard<std::mutex> lk(mutex_);
    if (samples_ < 30 || period_ <= 0.0) return false;
    period = period_;
    lastVblank = last_;
    return true;
}

}  // namespace gfg::live

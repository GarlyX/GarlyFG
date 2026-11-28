#include "live/vblank_tracker.hpp"

#include <cmath>

#include "garlyfg/timer.hpp"

namespace gfg::live {

bool VblankTracker::start(HMONITOR monitor) {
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
    thread_ = std::thread([this] {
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
                // Ignore missed vblanks / scheduling hiccups when learning the period.
                if (period_ <= 0.0) period_ = dt;
                else if (dt > 0.5 * period_ && dt < 1.5 * period_) period_ += (dt - period_) * 0.05;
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

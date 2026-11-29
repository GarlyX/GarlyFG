#pragma once
// Measures the vblank phase and period of the monitor that shows the game (per monitor: multi-monitor
// setups mix refresh rates, and DWM's global timing info does not say which one it describes).
// A background thread waits on IDXGIOutput::WaitForVBlank and timestamps every vblank.

#include <windows.h>
#include <dxgi.h>
#include <wrl/client.h>

#include <atomic>
#include <mutex>
#include <thread>

namespace gfg::live {

class VblankTracker {
public:
    ~VblankTracker() { stop(); }
    // nominalHz: the monitor's mode refresh rate (0 = unknown); it seeds and bounds the measured period.
    bool start(HMONITOR monitor, double nominalHz = 0.0);
    void stop();
    // period (s) and the time of the latest vblank (QPC seconds); false until enough vblanks were seen.
    bool get(double& period, double& lastVblank) const;

private:
    Microsoft::WRL::ComPtr<IDXGIOutput> output_;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    mutable std::mutex mutex_;
    double period_ = 0.0, last_ = 0.0;
    int samples_ = 0;
};

}  // namespace gfg::live

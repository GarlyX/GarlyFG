#pragma once
// DXGI Desktop Duplication capture (Phase 12): duplicates the monitor that shows the target window and
// crops the window's area on the GPU. Alternative to Windows.Graphics.Capture:
//  + no per-window capture session, no yellow border on older Windows 10 builds, frames arrive as soon
//    as DWM composed them;
//  - the D3D11 device must live on the adapter that drives the monitor, the overlay must be excluded from
//    capture (WDA_EXCLUDEFROMCAPTURE) or GarlyFG would capture its own output, and the desktop's
//    composition rate is not the game's frame rate (frames without a dirty rect in the window are skipped).

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <string>

#include "live/wgc_capture.hpp"

namespace gfg::live {

class DxgiCapture {
public:
    using Frame = WgcCapture::Frame;

    DxgiCapture() = default;
    ~DxgiCapture() { stop(); }

    bool start(ID3D11Device* device, HWND window, std::string* error);
    void stop();
    // Waits up to timeoutMs for a desktop frame whose dirty region touches the window.
    bool acquire(Frame& out, int timeoutMs);
    void release() {}  // the cropped copy is owned by this class; nothing to return
    bool closed() const { return lost_ && !window_; }

private:
    bool duplicate(std::string* error);

    template <class T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;
    HWND window_ = nullptr;
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> ctx_;
    ComPtr<IDXGIOutput1> output_;
    ComPtr<IDXGIOutputDuplication> dupl_;
    ComPtr<ID3D11Texture2D> crop_[2];  // alternating so the consumer's previous frame stays valid
    int cropIndex_ = 0;
    RECT desktop_{};                   // output's desktop coordinates
    int cropW_ = 0, cropH_ = 0;
    // Content check: our own overlay (although excluded from capture) still marks the window area dirty on
    // every present, so new game frames are recognized by comparing 64 sample pixels with the previous frame.
    static constexpr int kSamples = 64;
    ComPtr<ID3D11Texture2D> probe_;     // kSamples x 1 staging
    uint32_t lastProbe_[kSamples] = {};
    bool haveProbe_ = false;
    double probeMsSum_ = 0.0;
    int probeCount_ = 0;

public:
    double probeMs() const { return probeCount_ ? probeMsSum_ / probeCount_ : 0.0; }

private:
    bool lost_ = false;
    double qpcToSeconds_ = 0.0;
};

}  // namespace gfg::live

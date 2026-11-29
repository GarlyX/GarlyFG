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

    // hdr: duplicate in R16G16B16A16_FLOAT (scRGB, IDXGIOutput5::DuplicateOutput1).
    bool start(ID3D11Device* device, HWND window, std::string* error, bool hdr = false);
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
    ComPtr<ID3D11Texture2D> crop_[2];  // current game frame + candidate (the consumer copies right away)
    int cropIndex_ = 0;
    RECT desktop_{};                   // output's desktop coordinates
    int cropW_ = 0, cropH_ = 0;
    // Content check: our own overlay (although excluded from capture) can still mark the window area dirty on
    // its presents, so a new game frame is recognized by comparing the whole window with the previous game
    // frame on the GPU (one uint read back). Reading it back waits for the GPU (2.4-3.7 ms per frame with The
    // Last of Us filling the GPU, uneven presents 25-28 %), and there it never found a repeated frame. So the
    // comparison normally runs one frame behind without waiting; only once it has seen a repeated frame does
    // the check wait for its answer, until no repeat was seen for 2 s.
    ComPtr<ID3D11ShaderResourceView> cropSrv_[2];
    bool haveCrop_ = false;
    ComPtr<ID3D11ComputeShader> compareCs_;
    ComPtr<ID3D11Buffer> flagBuf_, flagStaging_[2], cb_;
    int stagingIndex_ = 0;
    bool stagingPending_[2] = {false, false};
    double lastRepeat_ = -1e9;  // when a delivered frame was found to repeat the previous one (s)
    ComPtr<ID3D11UnorderedAccessView> flagUav_;
    double probeMsSum_ = 0.0;
    int probeCount_ = 0;
    bool createCompare(std::string* error);
    bool changed(int cand);

public:
    double probeMs() const { return probeCount_ ? probeMsSum_ / probeCount_ : 0.0; }

private:
    bool lost_ = false;
    bool hdr_ = false;
    double qpcToSeconds_ = 0.0;
};

}  // namespace gfg::live

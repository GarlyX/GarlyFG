#pragma once
// Windows.Graphics.Capture wrapper (C++/WinRT is confined to wgc_capture.cpp).

#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <memory>
#include <string>

namespace gfg::live {

class WgcCapture {
public:
    struct Frame {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;  // B8G8R8A8_UNORM, valid until release()/next acquire()
        int width = 0, height = 0;                         // content size (<= texture size)
        double time = 0;                                   // QPC based seconds (same clock as gfg::nowSeconds)
        int dropped = 0;                                   // older frames skipped in this acquire
    };

    WgcCapture();
    ~WgcCapture();

    // bufferCount: frame pool size (2 for live mode, more when every frame must be kept).
    // hdr: frames in R16G16B16A16_FLOAT (scRGB) instead of B8G8R8A8_UNORM.
    bool start(ID3D11Device* device, HWND window, std::string* error, int bufferCount = 2, bool hdr = false);
    // Captures a whole monitor (what DWM really composed, overlays included).
    bool startMonitor(ID3D11Device* device, HMONITOR monitor, std::string* error, int bufferCount = 2);
    void stop();
    // Waits up to timeoutMs for a frame and returns the newest one.
    // newestOnly = true: drop older queued frames (live mode). false: oldest first (recording).
    bool acquire(Frame& out, int timeoutMs, bool newestOnly = true);
    // The current frame is stale (the pool filled up while the caller was stuck and dropped newer frames): keep it and
    // wait up to timeoutMs for a frame captured after it. On success `out` holds the newer frame (the stale one is
    // returned to the pool); otherwise `out` and the current frame are unchanged.
    bool acquireNewer(Frame& out, int timeoutMs);
    void release();  // return the current frame to the pool
    bool closed() const;

private:
    bool startItem(ID3D11Device* device, HWND window, HMONITOR monitor, std::string* error, int bufferCount,
                   bool hdr = false);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace gfg::live

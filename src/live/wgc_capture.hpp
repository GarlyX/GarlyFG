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

    bool start(ID3D11Device* device, HWND window, std::string* error);
    void stop();
    // Waits up to timeoutMs for a frame and returns the newest one.
    bool acquire(Frame& out, int timeoutMs);
    void release();  // return the current frame to the pool
    bool closed() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace gfg::live

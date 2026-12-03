#pragma once

#include "live/dxgi_capture.hpp"
#include "live/wgc_capture.hpp"

namespace gfg::live {

// One of the two capture backends (Phase 12).
struct CaptureAny {
    WgcCapture wgc;
    DxgiCapture dxgi;
    bool useDxgi = false;
    bool acquire(WgcCapture::Frame& f, int timeoutMs) { return useDxgi ? dxgi.acquire(f, timeoutMs) : wgc.acquire(f, timeoutMs); }
    // Desktop duplication always hands out the current desktop, so only WGC frames can be stale.
    bool acquireNewer(WgcCapture::Frame& f, int timeoutMs) { return !useDxgi && wgc.acquireNewer(f, timeoutMs); }
    void release() { if (!useDxgi) wgc.release(); }
    bool closed() const { return useDxgi ? dxgi.closed() : wgc.closed(); }
    void stop() { wgc.stop(); dxgi.stop(); }
};

}  // namespace gfg::live

#pragma once
// Click-through, topmost overlay window that shows generated frames on top of the game.
// Uses a DirectComposition swap chain (works with layered/transparent windows, no redirection bitmap).

#include <windows.h>
#include <d2d1_1.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <string>

#include "garlyfg/counter_style.hpp"
#include "live/counter_renderer.hpp"

namespace gfg::live {

class OverlayPresenter {
public:
    OverlayPresenter() = default;
    ~OverlayPresenter() { destroy(); }

    // Must be called on the thread that will pump messages / present.
    // hdr: RGBA16F swap chain in scRGB (linear, 1.0 = 80 nits) for HDR monitors.
    bool create(ID3D11Device* device, std::string* error, bool hdr = false);
    void destroy();

    // Places the overlay over the visible bounds of `target` (what WGC captures) and shows/hides it.
    void track(HWND target, bool visible);
    void pumpMessages();

    // Draws srv stretched over the whole back buffer (format conversion + scaling).
    bool draw(ID3D11ShaderResourceView* srv);
    // tag: arrival time (seconds, QPC clock) of the real frame shown by this present, < 0 for generated frames.
    // Never blocks: a frame the swap chain cannot take right now is dropped (busyPresents() counts them).
    bool present(double tag = -1.0);
    uint64_t busyPresents() const { return busyPresents_; }
    // Display latency of real frames: DXGI frame statistics tell at which refresh (SyncQPCTime) a present
    // reached the screen; latency = that time - tag. Adds the samples seen since the last call.
    void pollDisplayLatency(double& sumMs, int& count);

    // FPS counter (e.g. "3x 49 → 147 FPS"), drawn with DirectWrite in the style's font, corner and colours.
    // Redrawn only when the values, the style or the graph change.
    void setCounter(const CounterValues& values, bool enabled);
    void setCounterStyle(const CounterStyle& style);
    // Frame-time graph of the counter: up to 32 output frame intervals in ms, scaled to 2x targetMs (a bar at half
    // height = on target). Shown when the style includes kCounterGraph.
    void setGraph(const float* intervalsMs, int count, float targetMs);
    // Hide the overlay from screen capture (WDA_EXCLUDEFROMCAPTURE, Windows 10 2004+). Needed when GarlyFG
    // itself captures the monitor (DXGI duplication); note that recorders (OBS display capture) then don't
    // see the generated frames either.
    bool setExcludeFromCapture(bool exclude);

    bool visible() const { return visible_; }
    HWND hwnd() const { return hwnd_; }

private:
    template <class T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;

    bool resize(int w, int h);
    void renderHud();

    struct alignas(16) HudConstants {
        float rect[4];  // counter texture placement: x, y, width, height (pixels)
        float info[4];  // enabled, brightness, HDR
    };
    ComPtr<ID3D11Buffer> hudCb_;
    CounterRenderer counter_;
    CounterStyle style_;
    CounterValues values_;
    bool hudEnabled_ = false;
    bool hudDirty_ = true;
    float hudRect_[4] = {};
    float graph_[32] = {};
    int graphCount_ = 0;
    ComPtr<ID2D1Factory1> d2dFactory_;
    ComPtr<ID2D1DeviceContext> d2dCtx_;
    ComPtr<ID3D11Texture2D> hudTex_;
    ComPtr<ID3D11ShaderResourceView> hudSrv_;
    ComPtr<ID2D1Bitmap1> hudBitmap_;
    int hudTexW_ = 0, hudTexH_ = 0;

    HWND hwnd_ = nullptr;
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> ctx_;
    ComPtr<IDXGISwapChain1> swapChain_;
    ComPtr<ID3D11RenderTargetView> rtv_;
    ComPtr<IDCompositionDevice> dcomp_;
    ComPtr<IDCompositionTarget> target_;
    ComPtr<IDCompositionVisual> visual_;
    ComPtr<ID3D11VertexShader> vs_;
    ComPtr<ID3D11PixelShader> ps_;
    ComPtr<ID3D11SamplerState> sampler_;
    RECT rect_{0, 0, 0, 0};
    uint64_t busyPresents_ = 0;
    int width_ = 0, height_ = 0;
    int inset_[4] = {};  // client area of the target inside the overlay: left, top, right, bottom (pixels)
    bool visible_ = false;
    bool hdr_ = false;
    HANDLE waitable_ = nullptr;  // frame latency waitable object
    struct PresentTag {
        UINT count = 0;
        double tag = -1.0;
    };
    PresentTag tags_[128];
    UINT lastStatCount_ = 0;
    double qpcToSeconds_ = 0.0;
};

// Bounds DWM draws for the window (= what Windows.Graphics.Capture captures, without shadow).
RECT visibleWindowBounds(HWND window);

}  // namespace gfg::live

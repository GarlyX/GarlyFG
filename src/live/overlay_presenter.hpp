#pragma once
// Click-through, topmost overlay window that shows generated frames on top of the game.
// Uses a DirectComposition swap chain (works with layered/transparent windows, no redirection bitmap).

#include <windows.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <string>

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

    // Small on-screen counter, e.g. "2x 68>117 FPS", with an optional second line ("12.3ms 3.33x").
    // Supported characters: 0-9 x > F P S s . M m and space.
    void setHud(const std::string& text, bool enabled, const std::string& line2 = std::string());
    // Counter corner: 0 top left, 1 top right, 2 bottom left, 3 bottom right; scale multiplies the text size.
    void setHudLayout(int corner, float scale);
    // Frame-time graph under the counter (Phase 18): up to 32 output frame intervals in ms, scaled to
    // 2x targetMs (a bar at half height = on target). Drawn when the counter is enabled.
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

    struct alignas(16) HudConstants {
        uint32_t text[4];  // glyph indices, 4 per uint
        float hud[4];      // enabled, count, scale, brightness
        float graph[32];   // bar heights 0..1 (frame-time graph)
        float graphInfo[4];  // bar count, text lines, block origin x, y
        uint32_t text2[4];   // second line glyphs
        float hud2[4];       // second line glyph count
    };
    ComPtr<ID3D11Buffer> hudCb_;
    std::string hudText_, hudText2_;
    int hudCorner_ = 0;
    float hudScale_ = 1.0f;
    bool hudEnabled_ = false;
    bool hudDirty_ = true;
    float graph_[32] = {};
    int graphCount_ = 0;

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

#pragma once
// Click-through, topmost overlay window that shows generated frames on top of the game.
// Uses a DirectComposition swap chain (works with layered/transparent windows, no redirection bitmap).

#include <windows.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dxgi1_3.h>
#include <wrl/client.h>

#include <string>

namespace gfg::live {

class OverlayPresenter {
public:
    OverlayPresenter() = default;
    ~OverlayPresenter() { destroy(); }

    // Must be called on the thread that will pump messages / present.
    bool create(ID3D11Device* device, std::string* error);
    void destroy();

    // Places the overlay over the visible bounds of `target` (what WGC captures) and shows/hides it.
    void track(HWND target, bool visible);
    void pumpMessages();

    // Draws srv stretched over the whole back buffer (format conversion + scaling).
    bool draw(ID3D11ShaderResourceView* srv);
    bool present();

    // Small on-screen counter in the top-left corner, e.g. "2x 68>117 FPS".
    // Supported characters: 0-9 x > F P S and space.
    void setHud(const std::string& text, bool enabled);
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
        float hud[4];      // enabled, count, scale, -
    };
    ComPtr<ID3D11Buffer> hudCb_;
    std::string hudText_;
    bool hudEnabled_ = false;
    bool hudDirty_ = true;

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
    int width_ = 0, height_ = 0;
    bool visible_ = false;
    HANDLE waitable_ = nullptr;  // frame latency waitable object
};

// Bounds DWM draws for the window (= what Windows.Graphics.Capture captures, without shadow).
RECT visibleWindowBounds(HWND window);

}  // namespace gfg::live

#pragma once
// Click-through, topmost overlay window that shows generated frames on top of the game.
// Uses a DirectComposition swap chain (works with layered/transparent windows, no redirection bitmap).

#include <windows.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dxgi1_2.h>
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

    bool visible() const { return visible_; }
    HWND hwnd() const { return hwnd_; }

private:
    template <class T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;

    bool resize(int w, int h);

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
};

// Bounds DWM draws for the window (= what Windows.Graphics.Capture captures, without shadow).
RECT visibleWindowBounds(HWND window);

}  // namespace gfg::live

#include "live/overlay_presenter.hpp"

#include <d3dcompiler.h>
#include <dwmapi.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string>

namespace gfg::live {

namespace {

constexpr wchar_t kClassName[] = L"GarlyFGOverlay";

const char kBlitHlsl[] = R"HLSL(
struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
VSOut VSMain(uint id : SV_VertexID)
{
    VSOut o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.uv = uv;
    o.pos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return o;
}
Texture2D    gTex : register(t0);
SamplerState gSmp : register(s0);
float4 PSMain(VSOut i) : SV_Target
{
    return float4(gTex.Sample(gSmp, i.uv).rgb, 1.0);
}
// GARLYFG_OVERLAY_DEBUG=1: red tint + frame stripe, proves on screen that the overlay is active.
float4 PSDebug(VSOut i) : SV_Target
{
    float3 c = gTex.Sample(gSmp, i.uv).rgb;
    return float4(c.r * 0.6 + 0.4, c.g * 0.5, c.b * 0.5, 1.0);
}
)HLSL";

LRESULT CALLBACK overlayProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_NCHITTEST: return HTTRANSPARENT;         // never take mouse input
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;     // never steal focus from the game
        default: return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

}  // namespace

RECT visibleWindowBounds(HWND window) {
    RECT r{};
    if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))) GetWindowRect(window, &r);
    return r;
}

bool OverlayPresenter::create(ID3D11Device* device, std::string* error) {
    destroy();
    device_ = device;
    device_->GetImmediateContext(&ctx_);

    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = overlayProc;
    wc.hInstance = inst;
    wc.lpszClassName = kClassName;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassExW(&wc);  // fails harmlessly if already registered

    // Experimental presentation modes (GARLYFG_OVERLAY_MODE): dcomp (default), dcomp-nolayer, hwnd, hwnd-nolayer
    const char* modeEnv = std::getenv("GARLYFG_OVERLAY_MODE");
    const std::string mode = modeEnv ? modeEnv : "dcomp";
    const bool useDComp = mode.rfind("dcomp", 0) == 0;
    const bool layered = mode.find("nolayer") == std::string::npos;
    // LAYERED + TRANSPARENT = click-through, NOREDIRECTIONBITMAP = content only via DirectComposition.
    DWORD ex = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    if (layered) ex |= WS_EX_LAYERED | WS_EX_TRANSPARENT;
    if (useDComp) ex |= WS_EX_NOREDIRECTIONBITMAP;
    hwnd_ = CreateWindowExW(ex, kClassName, L"GarlyFG Overlay", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, inst, nullptr);
    if (!hwnd_) {
        if (error) *error = "overlay penceresi oluşturulamadı";
        return false;
    }
    if (layered) SetLayeredWindowAttributes(hwnd_, 0, 255, LWA_ALPHA);

    ComPtr<IDXGIDevice> dxgiDevice;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory;
    HRESULT hr = device_.As(&dxgiDevice);
    if (SUCCEEDED(hr)) hr = dxgiDevice->GetAdapter(&adapter);
    if (SUCCEEDED(hr)) hr = adapter->GetParent(IID_PPV_ARGS(&factory));
    if (FAILED(hr)) {
        if (error) *error = "DXGI fabrikası alınamadı";
        return false;
    }
    width_ = 64;
    height_ = 64;
    DXGI_SWAP_CHAIN_DESC1 sd{};
    sd.Width = static_cast<UINT>(width_);
    sd.Height = static_cast<UINT>(height_);
    sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.Scaling = DXGI_SCALING_STRETCH;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    if (!useDComp) {
        sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        sd.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
        hr = factory->CreateSwapChainForHwnd(device_.Get(), hwnd_, &sd, nullptr, nullptr, &swapChain_);
        if (FAILED(hr)) {
            if (error) *error = "hwnd swap chain oluşturulamadı";
            return false;
        }
        factory->MakeWindowAssociation(hwnd_, DXGI_MWA_NO_ALT_ENTER);
    } else {
    hr = factory->CreateSwapChainForComposition(device_.Get(), &sd, nullptr, &swapChain_);
    if (FAILED(hr)) {
        if (error) *error = "composition swap chain oluşturulamadı";
        return false;
    }
    hr = DCompositionCreateDevice(dxgiDevice.Get(), IID_PPV_ARGS(&dcomp_));
    if (SUCCEEDED(hr)) hr = dcomp_->CreateTargetForHwnd(hwnd_, TRUE, &target_);
    if (SUCCEEDED(hr)) hr = dcomp_->CreateVisual(&visual_);
    if (SUCCEEDED(hr)) hr = visual_->SetContent(swapChain_.Get());
    if (SUCCEEDED(hr)) hr = target_->SetRoot(visual_.Get());
    if (SUCCEEDED(hr)) hr = dcomp_->Commit();
    if (FAILED(hr)) {
        if (error) *error = "DirectComposition kurulamadı";
        return false;
    }
    }

    ComPtr<ID3DBlob> vsb, psb, err;
    const char* dbg = std::getenv("GARLYFG_OVERLAY_DEBUG");
    const char* psEntry = (dbg && dbg[0] == '1') ? "PSDebug" : "PSMain";
    if (FAILED(D3DCompile(kBlitHlsl, sizeof(kBlitHlsl) - 1, "blit", nullptr, nullptr, "VSMain", "vs_5_0", 0, 0, &vsb, &err)) ||
        FAILED(D3DCompile(kBlitHlsl, sizeof(kBlitHlsl) - 1, "blit", nullptr, nullptr, psEntry, "ps_5_0", 0, 0, &psb, &err)) ||
        FAILED(device_->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &vs_)) ||
        FAILED(device_->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &ps_))) {
        if (error) *error = "overlay shader derlenemedi";
        return false;
    }
    D3D11_SAMPLER_DESC smp{};
    smp.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    smp.AddressU = smp.AddressV = smp.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    smp.MaxLOD = D3D11_FLOAT32_MAX;
    device_->CreateSamplerState(&smp, &sampler_);
    return resize(width_, height_);
}

void OverlayPresenter::destroy() {
    rtv_.Reset();
    visual_.Reset();
    target_.Reset();
    dcomp_.Reset();
    swapChain_.Reset();
    vs_.Reset();
    ps_.Reset();
    sampler_.Reset();
    ctx_.Reset();
    device_.Reset();
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    visible_ = false;
    rect_ = RECT{0, 0, 0, 0};
}

bool OverlayPresenter::resize(int w, int h) {
    w = std::max(1, w);
    h = std::max(1, h);
    rtv_.Reset();
    if (w != width_ || h != height_) {
        ctx_->OMSetRenderTargets(0, nullptr, nullptr);
        ctx_->Flush();
        if (FAILED(swapChain_->ResizeBuffers(0, static_cast<UINT>(w), static_cast<UINT>(h), DXGI_FORMAT_UNKNOWN, 0)))
            return false;
        width_ = w;
        height_ = h;
    }
    ComPtr<ID3D11Texture2D> back;
    if (FAILED(swapChain_->GetBuffer(0, IID_PPV_ARGS(&back)))) return false;
    return SUCCEEDED(device_->CreateRenderTargetView(back.Get(), nullptr, &rtv_));
}

void OverlayPresenter::track(HWND target, bool visible) {
    if (!hwnd_) return;
    const RECT r = visibleWindowBounds(target);
    const int w = r.right - r.left, h = r.bottom - r.top;
    const bool moved = std::memcmp(&r, &rect_, sizeof(RECT)) != 0;
    if (moved) {
        rect_ = r;
        if (w != width_ || h != height_) resize(w, h);
        SetWindowPos(hwnd_, HWND_TOPMOST, r.left, r.top, w, h, SWP_NOACTIVATE);
    }
    if (visible != visible_) {
        ShowWindow(hwnd_, visible ? SW_SHOWNOACTIVATE : SW_HIDE);
        if (visible) SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        visible_ = visible;
    }
}

void OverlayPresenter::pumpMessages() {
    MSG msg;
    while (PeekMessageW(&msg, hwnd_, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

bool OverlayPresenter::draw(ID3D11ShaderResourceView* srv) {
    if (!rtv_ || !srv) return false;
    ID3D11RenderTargetView* rtvs[] = {rtv_.Get()};
    ctx_->OMSetRenderTargets(1, rtvs, nullptr);
    D3D11_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(width_), static_cast<float>(height_), 0.0f, 1.0f};
    ctx_->RSSetViewports(1, &vp);
    ctx_->IASetInputLayout(nullptr);
    ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx_->VSSetShader(vs_.Get(), nullptr, 0);
    ctx_->PSSetShader(ps_.Get(), nullptr, 0);
    ctx_->PSSetShaderResources(0, 1, &srv);
    ID3D11SamplerState* smp[] = {sampler_.Get()};
    ctx_->PSSetSamplers(0, 1, smp);
    ctx_->Draw(3, 0);
    // Unbind: the source texture is written by compute shaders right after.
    ID3D11ShaderResourceView* nullSrv = nullptr;
    ctx_->PSSetShaderResources(0, 1, &nullSrv);
    ctx_->OMSetRenderTargets(0, nullptr, nullptr);
    return true;
}

bool OverlayPresenter::present() {
    if (!swapChain_) return false;
    const HRESULT hr = swapChain_->Present(0, 0);
    return SUCCEEDED(hr);
}

}  // namespace gfg::live

#include "live/overlay_presenter.hpp"

#include <d3dcompiler.h>
#include <dwmapi.h>

#include <algorithm>
#include <cmath>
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

// FPS counter: drawn by Direct2D / DirectWrite into gHudTex (premultiplied BGRA, sRGB), composited here at gHudRect.
cbuffer Hud : register(b0)
{
    float4 gHudRect;  // xy: top-left in pixels, zw: size
    float4 gHudInfo;  // x: enabled, y: brightness (1 SDR, ~2.5 = 200 nits in scRGB), z: HDR swap chain
};
Texture2D gHudTex : register(t1);

float3 DrawHud(float3 c, float2 px)
{
    if (gHudInfo.x < 0.5) return c;  // counter off: no further cost
    const float2 p = px - gHudRect.xy;
    if (any(p < 0.0) || any(p >= gHudRect.zw)) return c;
    const float4 h = gHudTex.Load(int3((int2)p, 0));
    if (h.a <= 0.0) return c;
    float3 rgb = h.rgb;
    if (gHudInfo.z > 0.5) rgb = pow(saturate(rgb / h.a), 2.2) * h.a * gHudInfo.y;  // sRGB -> linear scRGB
    return rgb + c * (1.0 - h.a);
}

float4 PSMain(VSOut i) : SV_Target
{
    float3 c = gTex.Sample(gSmp, i.uv).rgb;
    return float4(DrawHud(c, i.pos.xy), 1.0);
}
// GARLYFG_OVERLAY_DEBUG=1: red tint, proves on screen that the overlay is active.
float4 PSDebug(VSOut i) : SV_Target
{
    float3 c = gTex.Sample(gSmp, i.uv).rgb;
    c = float3(c.r * 0.6 + 0.4, c.g * 0.5, c.b * 0.5);
    return float4(DrawHud(c, i.pos.xy), 1.0);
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

void OverlayPresenter::setGraph(const float* intervalsMs, int count, float targetMs) {
    graphCount_ = std::clamp(count, 0, 32);
    for (int k = 0; k < graphCount_; ++k)
        graph_[k] = std::clamp(intervalsMs[k] / std::max(0.1f, 2.0f * targetMs), 0.0f, 1.0f);
    if (style_.items & kCounterGraph) hudDirty_ = true;
}

void OverlayPresenter::setCounter(const CounterValues& values, bool enabled) {
    const bool same = enabled == hudEnabled_ && values.multiplier == values_.multiplier &&
                      values.realFps == values_.realFps && values.outputFps == values_.outputFps &&
                      values.latencyMs == values_.latencyMs && values.ratio == values_.ratio &&
                      values.gpuMs == values_.gpuMs;
    if (same) return;
    values_ = values;
    hudEnabled_ = enabled;
    hudDirty_ = true;
}

void OverlayPresenter::setCounterStyle(const CounterStyle& style) {
    style_ = style;
    style_.corner = std::clamp(style_.corner, 0, 3);
    style_.scale = std::clamp(style_.scale, 0.5f, 3.0f);
    hudDirty_ = true;
}

// Draws the counter into the HUD texture (grown as needed) and places it in its corner.
void OverlayPresenter::renderHud() {
    hudRect_[2] = hudRect_[3] = 0.0f;
    if (!hudEnabled_ || !d2dCtx_) return;
    const float textPx = CounterRenderer::textPxFor(height_, style_.scale);
    const D2D1_SIZE_F sz = counter_.measure(style_, values_, graph_, graphCount_, textPx);
    const int w = std::min(width_, static_cast<int>(std::ceil(sz.width)));
    const int h = std::min(height_, static_cast<int>(std::ceil(sz.height)));
    if (w <= 0 || h <= 0) return;
    if (w > hudTexW_ || h > hudTexH_) {
        hudBitmap_.Reset();
        hudSrv_.Reset();
        hudTex_.Reset();
        d2dCtx_->SetTarget(nullptr);
        D3D11_TEXTURE2D_DESC td{};
        td.Width = static_cast<UINT>(w + 64);  // slack: the text width changes with the numbers
        td.Height = static_cast<UINT>(h + 16);
        td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        ComPtr<IDXGISurface> surface;
        const D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
        if (FAILED(device_->CreateTexture2D(&td, nullptr, &hudTex_)) ||
            FAILED(device_->CreateShaderResourceView(hudTex_.Get(), nullptr, &hudSrv_)) ||
            FAILED(hudTex_.As(&surface)) ||
            FAILED(d2dCtx_->CreateBitmapFromDxgiSurface(surface.Get(), &bp, &hudBitmap_))) {
            hudTex_.Reset();
            hudSrv_.Reset();
            hudBitmap_.Reset();
            hudTexW_ = hudTexH_ = 0;
            return;
        }
        hudTexW_ = static_cast<int>(td.Width);
        hudTexH_ = static_cast<int>(td.Height);
    }
    d2dCtx_->SetTarget(hudBitmap_.Get());
    d2dCtx_->BeginDraw();
    d2dCtx_->Clear(D2D1::ColorF(0, 0, 0, 0));
    counter_.draw(d2dCtx_.Get(), style_, values_, graph_, graphCount_, textPx, 0.0f, 0.0f);
    if (FAILED(d2dCtx_->EndDraw())) return;
    // Placed in the game's client area: the overlay covers the whole window as WGC captures it (title bar and border
    // included), and in a windowed game the counter sat on the title bar.
    const float cl = static_cast<float>(inset_[0]), ct = static_cast<float>(inset_[1]);
    const float cw = static_cast<float>(std::max(1, width_ - inset_[0] - inset_[2]));
    const float ch = static_cast<float>(std::max(1, height_ - inset_[1] - inset_[3]));
    const float margin = std::round(style_.margin * ch / 1080.0f);
    const bool right = style_.corner == 1 || style_.corner == 3, bottom = style_.corner >= 2;
    hudRect_[0] = right ? std::max(0.0f, cl + cw - w - margin) : cl + margin;
    hudRect_[1] = bottom ? std::max(0.0f, ct + ch - h - margin) : ct + margin;
    hudRect_[2] = static_cast<float>(w);
    hudRect_[3] = static_cast<float>(h);
}

bool OverlayPresenter::setExcludeFromCapture(bool exclude) {
    if (!hwnd_) return false;
    constexpr DWORD kExcludeFromCapture = 0x00000011;  // WDA_EXCLUDEFROMCAPTURE (older SDK headers lack it)
    return SetWindowDisplayAffinity(hwnd_, exclude ? kExcludeFromCapture : WDA_NONE) != FALSE;
}

RECT visibleWindowBounds(HWND window) {
    RECT r{};
    if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))) GetWindowRect(window, &r);
    return r;
}

bool OverlayPresenter::create(ID3D11Device* device, std::string* error, bool hdr) {
    destroy();
    hdr_ = hdr;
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
    sd.Format = hdr_ ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.Scaling = DXGI_SCALING_STRETCH;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    // Waitable swap chain: we wait until DWM can take a new frame instead of blocking in Present.
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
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
    if (hdr_) {
        // scRGB: the captured HDR frames (linear Rec.709 primaries, 1.0 = 80 nits) are shown as is.
        ComPtr<IDXGISwapChain3> sc3;
        if (FAILED(swapChain_.As(&sc3)) || FAILED(sc3->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709))) {
            if (error) *error = "HDR (scRGB) swap chain renk uzayı ayarlanamadı";
            return false;
        }
    }
    {
        ComPtr<IDXGISwapChain2> sc2;
        if (SUCCEEDED(swapChain_.As(&sc2))) {
            sc2->SetMaximumFrameLatency(1);
            waitable_ = sc2->GetFrameLatencyWaitableObject();
        }
    }

    ComPtr<ID3DBlob> vsb, psb, err;
    const char* dbg = std::getenv("GARLYFG_OVERLAY_DEBUG");
    const char* psEntry = (dbg && dbg[0] == '1') ? "PSDebug" : "PSMain";
    if (FAILED(D3DCompile(kBlitHlsl, sizeof(kBlitHlsl) - 1, "blit", nullptr, nullptr, "VSMain", "vs_5_0", 0, 0, &vsb, &err)) ||
        FAILED(D3DCompile(kBlitHlsl, sizeof(kBlitHlsl) - 1, "blit", nullptr, nullptr, psEntry, "ps_5_0", 0, 0, &psb, &err)) ||
        FAILED(device_->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &vs_)) ||
        FAILED(device_->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &ps_))) {
        if (error) {
            *error = "overlay shader derlenemedi";
            if (err) *error += std::string(": ") + static_cast<const char*>(err->GetBufferPointer());
        }
        return false;
    }
    D3D11_BUFFER_DESC cbd{};
    cbd.ByteWidth = sizeof(HudConstants);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device_->CreateBuffer(&cbd, nullptr, &hudCb_))) {
        if (error) *error = "overlay sabit tamponu oluşturulamadı";
        return false;
    }
    hudDirty_ = true;
    // Direct2D on the same device for the counter (the device is created with BGRA support). Without it the
    // overlay still works, only without the counter.
    {
        D2D1_FACTORY_OPTIONS fo{};
        ComPtr<ID2D1Device> d2dDevice;
        if (SUCCEEDED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &fo,
                                        reinterpret_cast<void**>(d2dFactory_.ReleaseAndGetAddressOf()))) &&
            SUCCEEDED(d2dFactory_->CreateDevice(dxgiDevice.Get(), &d2dDevice)) &&
            SUCCEEDED(d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &d2dCtx_))) {
            d2dCtx_->SetDpi(96.0f, 96.0f);
            d2dCtx_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        } else {
            d2dCtx_.Reset();
        }
    }
    D3D11_SAMPLER_DESC smp{};
    smp.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    smp.AddressU = smp.AddressV = smp.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    smp.MaxLOD = D3D11_FLOAT32_MAX;
    device_->CreateSamplerState(&smp, &sampler_);
    return resize(width_, height_);
}

void OverlayPresenter::destroy() {
    if (waitable_) {
        CloseHandle(waitable_);
        waitable_ = nullptr;
    }
    rtv_.Reset();
    if (d2dCtx_) d2dCtx_->SetTarget(nullptr);
    hudBitmap_.Reset();
    hudSrv_.Reset();
    hudTex_.Reset();
    hudTexW_ = hudTexH_ = 0;
    d2dCtx_.Reset();
    d2dFactory_.Reset();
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
        if (FAILED(swapChain_->ResizeBuffers(0, static_cast<UINT>(w), static_cast<UINT>(h), DXGI_FORMAT_UNKNOWN,
                                             DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT)))
            return false;
        width_ = w;
        hudDirty_ = true;  // text scale follows the overlay height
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
        // A failed resize leaves no render target (draw() would fail silently): forget the rect so the next
        // frame tries again instead of staying blank until the window changes size.
        if ((w != width_ || h != height_ || !rtv_) && !resize(w, h)) rect_ = RECT{0, 0, 0, 0};
        SetWindowPos(hwnd_, HWND_TOPMOST, r.left, r.top, w, h, SWP_NOACTIVATE);
    }
    // Client area inside the captured bounds (title bar / borders of a windowed game): where the counter goes.
    RECT cr{};
    POINT tl{0, 0};
    if (GetClientRect(target, &cr) && ClientToScreen(target, &tl)) {
        const int in[4] = {std::clamp(static_cast<int>(tl.x - r.left), 0, std::max(0, w / 2)),
                           std::clamp(static_cast<int>(tl.y - r.top), 0, std::max(0, h / 2)),
                           std::clamp(static_cast<int>(r.right - (tl.x + cr.right)), 0, std::max(0, w / 2)),
                           std::clamp(static_cast<int>(r.bottom - (tl.y + cr.bottom)), 0, std::max(0, h / 2))};
        if (std::memcmp(in, inset_, sizeof(inset_)) != 0) {
            std::memcpy(inset_, in, sizeof(inset_));
            hudDirty_ = true;
        }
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
    // Only render once the swap chain can accept the frame (bounded wait: never stall the pipeline).
    if (waitable_ && visible_) WaitForSingleObjectEx(waitable_, 20, TRUE);
    if (hudDirty_) renderHud();  // Direct2D: before our state is set (it changes pipeline state)
    ID3D11RenderTargetView* rtvs[] = {rtv_.Get()};
    ctx_->OMSetRenderTargets(1, rtvs, nullptr);
    D3D11_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(width_), static_cast<float>(height_), 0.0f, 1.0f};
    ctx_->RSSetViewports(1, &vp);
    ctx_->IASetInputLayout(nullptr);
    ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx_->VSSetShader(vs_.Get(), nullptr, 0);
    ctx_->PSSetShader(ps_.Get(), nullptr, 0);
    // Direct2D (counter texture) may leave its own blend / rasterizer / depth state bound.
    ctx_->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
    ctx_->OMSetDepthStencilState(nullptr, 0);
    ctx_->RSSetState(nullptr);
    ID3D11ShaderResourceView* srvs[] = {srv, hudSrv_.Get()};
    ctx_->PSSetShaderResources(0, 2, srvs);
    ID3D11SamplerState* smp[] = {sampler_.Get()};
    ctx_->PSSetSamplers(0, 1, smp);
    if (hudDirty_ && hudCb_) {
        D3D11_MAPPED_SUBRESOURCE m{};
        if (SUCCEEDED(ctx_->Map(hudCb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
            HudConstants hc{};
            for (int k = 0; k < 4; ++k) hc.rect[k] = hudRect_[k];
            hc.info[0] = hudEnabled_ && hudSrv_ && hudRect_[2] > 0.0f ? 1.0f : 0.0f;
            hc.info[1] = hdr_ ? 2.5f : 1.0f;
            hc.info[2] = hdr_ ? 1.0f : 0.0f;
            std::memcpy(m.pData, &hc, sizeof(hc));
            ctx_->Unmap(hudCb_.Get(), 0);
            hudDirty_ = false;
        }
    }
    ID3D11Buffer* cbs[] = {hudCb_.Get()};
    ctx_->PSSetConstantBuffers(0, 1, cbs);
    ctx_->Draw(3, 0);
    // Unbind: the source texture is written by compute shaders right after.
    ID3D11ShaderResourceView* nullSrvs[2] = {};
    ctx_->PSSetShaderResources(0, 2, nullSrvs);
    ctx_->OMSetRenderTargets(0, nullptr, nullptr);
    return true;
}

bool OverlayPresenter::present(double tag) {
    if (!swapChain_) return false;
    // DO_NOT_WAIT: a blocking Present was seen to hang for seconds at session end (stop() then had to abandon
    // the thread). draw() already waits (bounded) for the frame latency object, so a busy queue is rare.
    const HRESULT hr = swapChain_->Present(0, DXGI_PRESENT_DO_NOT_WAIT);
    if (hr == DXGI_ERROR_WAS_STILL_DRAWING) {
        ++busyPresents_;
        return false;
    }
    UINT pc = 0;
    if (SUCCEEDED(hr) && SUCCEEDED(swapChain_->GetLastPresentCount(&pc))) tags_[pc % 128] = {pc, tag};
    return SUCCEEDED(hr);
}

void OverlayPresenter::pollDisplayLatency(double& sumMs, int& count) {
    if (!swapChain_) return;
    if (qpcToSeconds_ == 0.0) {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        qpcToSeconds_ = 1.0 / static_cast<double>(f.QuadPart);
    }
    DXGI_FRAME_STATISTICS st{};
    if (FAILED(swapChain_->GetFrameStatistics(&st)) || st.PresentCount == lastStatCount_ || st.SyncQPCTime.QuadPart == 0)
        return;
    lastStatCount_ = st.PresentCount;
    const PresentTag& t = tags_[st.PresentCount % 128];
    if (t.count != st.PresentCount || t.tag < 0.0) return;
    const double lat = static_cast<double>(st.SyncQPCTime.QuadPart) * qpcToSeconds_ - t.tag;
    if (lat > 0.0 && lat < 0.5) {
        sumMs += lat * 1000.0;
        ++count;
    }
}

}  // namespace gfg::live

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

// On-screen counter: up to 16 glyph indices (4 per uint), x = enabled, y = glyph count, z = pixel scale.
// Optional second line (gText2 / gHud2.x glyphs); the block (text lines + graph) sits in a corner at gGraphInfo.zw.
cbuffer Hud : register(b0)
{
    uint4  gText;
    float4 gHud;
    float4 gGraph[8];   // 32 bar heights (0..1)
    float4 gGraphInfo;  // x: bar count, y: text lines (1-2), zw: block origin in pixels
    uint4  gText2;
    float4 gHud2;       // x: glyph count of the second line
};

// 3x5 bitmap font, row-major from the top, 3 bits per row (MSB = left), bit 14 = top-left.
// 0-9, x, >, F, P, S, space, '.', M
static const uint kGlyphs[18] = {
    0x7B6F, 0x2C97, 0x73E7, 0x73CF, 0x5BC9, 0x79CF, 0x79EF, 0x7249,
    0x7BEF, 0x7BCF, 0x0AA8, 0x4454, 0x79A4, 0x7BE4, 0x79CF, 0x0000, 0x0002, 0x5FED };

// Frame-time graph under the counter: one bar per output frame (height = interval / 2x target).
float3 DrawGraph(float3 c, float2 px)
{
    const uint n = (uint)gGraphInfo.x;
    if (gHud.x < 0.5 || n == 0) return c;
    const float s = gHud.z;
    const float2 o = gGraphInfo.zw + float2(0.0, 8.0 * s * gGraphInfo.y);
    const float2 size = float2(n * 2.0 * s / 3.0 + 2.0, 8.0 * s);
    if (any(px < o) || any(px >= o + size)) return c;
    c *= 0.3;
    const uint i = min((uint)((px.x - o.x) / (2.0 * s / 3.0)), n - 1);
    const float hgt = gGraph[i / 4][i % 4];
    const float y = 1.0 - (px.y - o.y) / size.y;  // 0 bottom .. 1 top
    if (abs(y - 0.5) < 0.5 / size.y) return float3(0.6, 0.6, 0.6) * gHud.w;  // target line
    // Bar height 0.5 = on target: green up to 1.2x the target interval, yellow up to 1.5x, red above (a hitch).
    if (y <= hgt)
        c = (hgt > 0.75 ? float3(1.0, 0.3, 0.25) : (hgt > 0.6 ? float3(1.0, 0.85, 0.2) : float3(0.25, 1.0, 0.5))) * gHud.w;
    return c;
}

float3 DrawLine(float3 c, float2 px, float2 o, uint4 text, uint count, float3 color)
{
    const float  s = gHud.z;
    const float2 boxMax = o + float2((count * 4 + 1) * s, 7.0 * s);
    if (count == 0 || any(px < o) || any(px >= boxMax)) return c;
    c *= 0.3;  // dark backdrop keeps the text readable on any content
    const float2 lp = (px - o) / s - 1.0;  // font pixel coordinates (1 px margin)
    if (lp.x < 0.0 || lp.y < 0.0 || lp.y >= 5.0) return c;
    const uint ci = (uint)lp.x / 4;
    const uint gx = (uint)lp.x % 4;
    if (gx >= 3 || ci >= count) return c;
    const uint code = (text[ci / 4] >> ((ci % 4) * 8)) & 0xFF;
    const uint bit = 14 - ((uint)lp.y * 3 + gx);
    if ((kGlyphs[min(code, 17u)] >> bit) & 1) c = color * gHud.w;  // w: 1 (SDR) or ~2.5 (HDR, 200 nits)
    return c;
}

float3 DrawHud(float3 c, float2 px)
{
    if (gHud.x < 0.5) return c;  // counter off: no further cost
    c = DrawGraph(c, px);
    const float2 o = gGraphInfo.zw;
    c = DrawLine(c, px, o, gText, (uint)gHud.y, float3(0.25, 1.0, 0.8));
    if (gGraphInfo.y > 1.5) c = DrawLine(c, px, o + float2(0.0, 8.0 * gHud.z), gText2, (uint)gHud2.x, float3(0.8, 0.85, 1.0));
    return c;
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

// Maps text to glyph indices of kGlyphs (unknown characters become spaces).
uint8_t glyphIndex(char ch) {
    if (ch >= '0' && ch <= '9') return static_cast<uint8_t>(ch - '0');
    switch (ch) {
        case 'x': case 'X': return 10;
        case '>': return 11;
        case 'F': return 12;
        case 'P': return 13;
        case 'S': case 's': return 14;
        case '.': return 16;
        case 'm': case 'M': return 17;
        default: return 15;
    }
}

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
    hudDirty_ = true;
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
    if (hudDirty_ && hudCb_) {
        D3D11_MAPPED_SUBRESOURCE m{};
        if (SUCCEEDED(ctx_->Map(hudCb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
            HudConstants hc{};
            const size_t n = std::min<size_t>(hudText_.size(), 16);
            for (size_t k = 0; k < n; ++k) hc.text[k / 4] |= static_cast<uint32_t>(glyphIndex(hudText_[k])) << ((k % 4) * 8);
            const size_t n2 = std::min<size_t>(hudText2_.size(), 16);
            for (size_t k = 0; k < n2; ++k)
                hc.text2[k / 4] |= static_cast<uint32_t>(glyphIndex(hudText2_[k])) << ((k % 4) * 8);
            hc.hud[0] = (hudEnabled_ && n > 0) ? 1.0f : 0.0f;
            hc.hud[1] = static_cast<float>(n);
            // ~34 px tall text at 1080p at scale 1.
            const float s = std::max(2.0f, std::floor(static_cast<float>(std::max(3, height_ / 160)) * hudScale_ + 0.5f));
            hc.hud[2] = s;
            hc.hud[3] = hdr_ ? 2.5f : 1.0f;
            hc.hud2[0] = static_cast<float>(n2);
            for (int k = 0; k < 32; ++k) hc.graph[k] = graph_[k];
            hc.graphInfo[0] = static_cast<float>(graphCount_);
            const float lines = n2 > 0 ? 2.0f : 1.0f;
            hc.graphInfo[1] = lines;
            // Block size: widest of the text lines and the graph, lines * 8s + graph (8s) tall.
            const float textW = (static_cast<float>(std::max(n, n2)) * 4.0f + 1.0f) * s;
            const float graphW = graphCount_ * 2.0f * s / 3.0f + 2.0f;
            const float blockW = std::max(textW, graphW);
            const float blockH = lines * 8.0f * s + (graphCount_ > 0 ? 8.0f * s : 0.0f);
            const float margin = 2.0f * s;
            const bool right = hudCorner_ == 1 || hudCorner_ == 3, bottom = hudCorner_ >= 2;
            hc.graphInfo[2] = right ? std::max(0.0f, width_ - blockW - margin) : margin;
            hc.graphInfo[3] = bottom ? std::max(0.0f, height_ - blockH - margin) : margin;
            std::memcpy(m.pData, &hc, sizeof(hc));
            ctx_->Unmap(hudCb_.Get(), 0);
            hudDirty_ = false;
        }
    }
    ID3D11Buffer* cbs[] = {hudCb_.Get()};
    ctx_->PSSetConstantBuffers(0, 1, cbs);
    ctx_->Draw(3, 0);
    // Unbind: the source texture is written by compute shaders right after.
    ID3D11ShaderResourceView* nullSrv = nullptr;
    ctx_->PSSetShaderResources(0, 1, &nullSrv);
    ctx_->OMSetRenderTargets(0, nullptr, nullptr);
    return true;
}

void OverlayPresenter::setHud(const std::string& text, bool enabled, const std::string& line2) {
    if (text == hudText_ && enabled == hudEnabled_ && line2 == hudText2_) return;
    hudText_ = text;
    hudText2_ = line2;
    hudEnabled_ = enabled;
    hudDirty_ = true;
}

void OverlayPresenter::setHudLayout(int corner, float scale) {
    hudCorner_ = std::clamp(corner, 0, 3);
    hudScale_ = std::clamp(scale, 0.5f, 3.0f);
    hudDirty_ = true;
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

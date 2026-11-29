#include "gpu_present.hpp"

#include <d3dcompiler.h>

#include <algorithm>
#include <cstring>
#include <vector>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "garlyfg/timer.hpp"

namespace {

// ALU-heavy work per thread; the result is written so the compiler cannot drop the loop.
const char* const kLoad = R"HLSL(
cbuffer C : register(b0) { uint gIters; uint3 gPad; };
RWTexture2D<float4> gOut : register(u0);
[numthreads(16, 16, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    float4 v = float4(id.x * 0.0013, id.y * 0.0021, 0.31, 0.77);
    [loop] for (uint i = 0; i < gIters; ++i)
        v = frac(v * 1.0007 + sin(v.yzwx * 3.1) * 0.37);
    gOut[id.xy] = v;
}
)HLSL";

constexpr int kSide = 512;      // threads per dispatch: 512 x 512
constexpr int kDispatches = 6;  // per frame: split like a game's many passes, so other GPU work can interleave

}  // namespace

bool GpuPresenter::start(HWND hwnd, int width, int height, double fps, double loadShare, std::string* error) {
    width_ = width;
    height_ = height;
    targetMs_ = loadShare > 0.0 ? loadShare * 1000.0 / std::max(1.0, fps) : 0.0;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0};
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 1, D3D11_SDK_VERSION, &dev_,
                                 nullptr, &ctx_))) {
        if (error) *error = "D3D11 cihazı oluşturulamadı";
        return false;
    }
    ComPtr<IDXGIDevice> dxgiDev;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory;
    dev_.As(&dxgiDev);
    if (!dxgiDev || FAILED(dxgiDev->GetAdapter(&adapter)) || FAILED(adapter->GetParent(IID_PPV_ARGS(&factory)))) {
        if (error) *error = "DXGI fabrikası alınamadı";
        return false;
    }
    DXGI_SWAP_CHAIN_DESC1 sd{};
    sd.Width = static_cast<UINT>(width);
    sd.Height = static_cast<UINT>(height);
    sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.Scaling = DXGI_SCALING_STRETCH;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    if (FAILED(factory->CreateSwapChainForHwnd(dev_.Get(), hwnd, &sd, nullptr, nullptr, &swap_))) {
        if (error) *error = "takas zinciri oluşturulamadı";
        return false;
    }
    factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
    D3D11_TEXTURE2D_DESC td{};
    td.Width = static_cast<UINT>(width);
    td.Height = static_cast<UINT>(height);
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    if (FAILED(dev_->CreateTexture2D(&td, nullptr, &upload_))) {
        if (error) *error = "yükleme dokusu oluşturulamadı";
        return false;
    }
    {
        ComPtr<ID3DBlob> code, log;
        if (FAILED(D3DCompile(kLoad, std::strlen(kLoad), "load", nullptr, nullptr, "main", "cs_5_0",
                              D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &log)) ||
            FAILED(dev_->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &cs_))) {
            if (error) *error = "GPU yük gölgelendiricisi derlenemedi";
            return false;
        }
        D3D11_TEXTURE2D_DESC st = td;
        st.Width = st.Height = kSide;
        st.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
        st.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = 16;
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        if (FAILED(dev_->CreateTexture2D(&st, nullptr, &scratch_)) ||
            FAILED(dev_->CreateUnorderedAccessView(scratch_.Get(), nullptr, &scratchUav_)) ||
            FAILED(dev_->CreateBuffer(&bd, nullptr, &cb_))) {
            if (error) *error = "GPU yük kaynakları oluşturulamadı";
            return false;
        }
    }
    for (Timing& t : timing_) {
        D3D11_QUERY_DESC qd{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
        dev_->CreateQuery(&qd, &t.disjoint);
        qd.Query = D3D11_QUERY_TIMESTAMP;
        dev_->CreateQuery(&qd, &t.begin);
        dev_->CreateQuery(&qd, &t.mid);
        dev_->CreateQuery(&qd, &t.end);
    }
    return true;
}

bool GpuPresenter::createRenderTarget(std::string* error) {
    renderUav_.Reset();
    render_.Reset();
    uiSrv_.Reset();
    ui_.Reset();
    uiUsed_ = false;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = static_cast<UINT>(width_);
    td.Height = static_cast<UINT>(height_);
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
    if (FAILED(dev_->CreateTexture2D(&td, nullptr, &render_)) ||
        FAILED(dev_->CreateUnorderedAccessView(render_.Get(), nullptr, &renderUav_))) {
        if (error) *error = "çizim dokusu oluşturulamadı";
        return false;
    }
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(dev_->CreateTexture2D(&td, nullptr, &ui_)) || FAILED(dev_->CreateShaderResourceView(ui_.Get(), nullptr, &uiSrv_))) {
        if (error) *error = "arayüz dokusu oluşturulamadı";
        return false;
    }
    return true;
}

bool GpuPresenter::readLastFrame(std::vector<uint8_t>& rgba) {
    if (!render_) return false;
    D3D11_TEXTURE2D_DESC td{};
    render_->GetDesc(&td);
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    if (FAILED(dev_->CreateTexture2D(&td, nullptr, &staging))) return false;
    ctx_->CopyResource(staging.Get(), render_.Get());
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(ctx_->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m))) return false;
    rgba.resize(static_cast<size_t>(width_) * height_ * 4);
    for (int y = 0; y < height_; ++y)
        std::memcpy(&rgba[static_cast<size_t>(y) * width_ * 4], static_cast<const uint8_t*>(m.pData) + static_cast<size_t>(y) * m.RowPitch,
                    static_cast<size_t>(width_) * 4);
    ctx_->Unmap(staging.Get(), 0);
    return true;
}

void GpuPresenter::uploadUi(UiCanvas& ui) {
    if (!ui_ || ui.width() != width_ || ui.height() != height_) return;
    for (const UiCanvas::Box& b : ui.takeDirty()) {
        const D3D11_BOX box{static_cast<UINT>(b.x), static_cast<UINT>(b.y), 0, static_cast<UINT>(b.x + b.w),
                            static_cast<UINT>(b.y + b.h), 1};
        ctx_->UpdateSubresource(ui_.Get(), 0, &box, ui.pixels() + (static_cast<size_t>(b.y) * width_ + b.x) * 4,
                                static_cast<UINT>(width_ * 4), 0);
    }
    uiUsed_ = true;
}

bool GpuPresenter::startGame(const gfg::Game3D& scene, std::string* error) {
    if (!createRenderTarget(error)) return false;
    if (!game_.init(dev_.Get(), scene, error)) return false;
    haveGame_ = true;
    return true;
}

bool GpuPresenter::resize(int width, int height, std::string* error) {
    if (width == width_ && height == height_) return true;
    ctx_->ClearState();
    ctx_->Flush();
    if (FAILED(swap_->ResizeBuffers(2, static_cast<UINT>(width), static_cast<UINT>(height), DXGI_FORMAT_R8G8B8A8_UNORM, 0))) {
        if (error) *error = "takas zinciri yeniden boyutlanamadı";
        return false;
    }
    width_ = width;
    height_ = height;
    return createRenderTarget(error);
}

void GpuPresenter::setLoad(double fps, double loadShare) {
    targetMs_ = loadShare > 0.0 && fps > 0.0 ? loadShare * 1000.0 / fps : 0.0;
    calState_ = 0;
    renderSamples_.clear();
    for (Timing& t : timing_) t.state = -1;  // frames in flight were issued under the old target
}

// Calibration: (0) the frame's GPU time without extra work = the scene's rendering (median of 20 frames); (1) for
// 2 s the extra work is scaled until rendering + extra work = the target; (2) then it stays fixed: once another
// program (GarlyFG) shares the GPU the measured time grows, but a game's work per frame does not shrink because of
// that. Only the whole frame is timed: the GPU overlaps the independent render and load dispatches, so a timestamp
// between them does not split the time.
void GpuPresenter::collect() {
    for (Timing& t : timing_) {
        if (!t.pending) continue;
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj{};
        UINT64 b = 0, e = 0;
        if (ctx_->GetData(t.disjoint.Get(), &dj, sizeof(dj), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK ||
            ctx_->GetData(t.begin.Get(), &b, sizeof(b), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK ||
            ctx_->GetData(t.end.Get(), &e, sizeof(e), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK)
            continue;
        t.pending = false;
        if (dj.Disjoint || dj.Frequency == 0 || e < b || t.state != calState_) continue;
        const double total = static_cast<double>(e - b) * 1000.0 / static_cast<double>(dj.Frequency);
        totalMs_ = totalMs_ > 0.0 ? totalMs_ + (total - totalMs_) * 0.1 : total;
        if (std::getenv("GARLYFG_TW_DEBUG")) std::printf("gpu %.2f state %d it %.0f\n", total, calState_, iterations_);
        if (calState_ == 0) {
            renderSamples_.push_back(total);
            if (renderSamples_.size() >= 20) {
                std::sort(renderSamples_.begin(), renderSamples_.end());
                lastRenderMs_ = renderSamples_[renderSamples_.size() / 2];
                if (targetMs_ - lastRenderMs_ < 0.1) {
                    iterations_ = 0.0;
                    lastLoadMs_ = 0.0;
                    calState_ = 2;
                } else {
                    iterations_ = std::max(iterations_, 16.0);
                    calState_ = 1;
                    calStart_ = gfg::nowSeconds();
                }
            }
        } else if (calState_ == 1) {
            const double extra = targetMs_ - lastRenderMs_, load = total - lastRenderMs_;
            lastLoadMs_ = std::max(0.0, load);
            const double ratio = load > 0.05 ? std::clamp(extra / load, 0.5, 2.0) : 2.0;
            iterations_ = std::clamp(iterations_ * std::pow(ratio, 0.7), 1.0, 1e6);
            if (gfg::nowSeconds() - calStart_ > 2.0) calState_ = 2;
        }
    }
}

void GpuPresenter::beginFrame() {
    collect();
    Timing& t = timing_[timingIndex_];
    timingIndex_ = (timingIndex_ + 1) % 4;
    current_ = t.pending ? nullptr : &t;
    if (current_) t.state = calState_;
    if (current_) {
        ctx_->Begin(t.disjoint.Get());
        ctx_->End(t.begin.Get());
    }
}

void GpuPresenter::runLoad() {
    if (current_) ctx_->End(current_->mid.Get());
    if (!cs_ || iterations_ < 1.0 || calState_ == 0) return;  // state 0 measures the rendering alone
    const UINT c[4] = {static_cast<UINT>(iterations_ / kDispatches + 0.5), 0, 0, 0};
    ctx_->UpdateSubresource(cb_.Get(), 0, nullptr, c, 0, 0);
    ID3D11Buffer* cb = cb_.Get();
    ID3D11UnorderedAccessView* uav = scratchUav_.Get();
    ctx_->CSSetShader(cs_.Get(), nullptr, 0);
    ctx_->CSSetConstantBuffers(0, 1, &cb);
    ctx_->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
    for (int k = 0; k < kDispatches; ++k) ctx_->Dispatch(kSide / 16, kSide / 16, 1);
    ID3D11UnorderedAccessView* none = nullptr;
    ctx_->CSSetUnorderedAccessViews(0, 1, &none, nullptr);
}

void GpuPresenter::endFrame(ID3D11Texture2D* source) {
    if (current_) {
        ctx_->End(current_->end.Get());
        ctx_->End(current_->disjoint.Get());
        current_->pending = true;
        current_ = nullptr;
    }
    ComPtr<ID3D11Texture2D> back;
    if (SUCCEEDED(swap_->GetBuffer(0, IID_PPV_ARGS(&back)))) ctx_->CopyResource(back.Get(), source);
    swap_->Present(vsync_ ? 1 : 0, 0);
}

void GpuPresenter::present(const uint8_t* rgba, int rowPitch) {
    ctx_->UpdateSubresource(upload_.Get(), 0, nullptr, rgba, static_cast<UINT>(rowPitch), 0);
    beginFrame();
    runLoad();
    endFrame(upload_.Get());
}

void GpuPresenter::presentGame(const gfg::Game3DGpu::View& view) {
    beginFrame();
    gfg::Game3DGpu::View v = view;
    if (uiUsed_) v.overlay = uiSrv_.Get();
    game_.render(ctx_.Get(), renderUav_.Get(), width_, height_, v);
    runLoad();
    endFrame(render_.Get());
}

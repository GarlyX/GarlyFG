#include "live/dxgi_capture.hpp"

#include <dxgi1_6.h>

#include <algorithm>
#include <cstring>

#include <d3dcompiler.h>
#include <vector>

#include "garlyfg/timer.hpp"
#include "live/overlay_presenter.hpp"

namespace gfg::live {

namespace {

bool intersects(const RECT& a, const RECT& b) {
    return a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
}

const char* const kCompareCS = R"HLSL(
Texture2D<float4>   gA : register(t0);
Texture2D<float4>   gB : register(t1);
RWByteAddressBuffer gOut : register(u0);
cbuffer C : register(b0) { uint2 gSize; uint2 gPad; };
[numthreads(16, 16, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= gSize)) return;
    if (any(gA.Load(int3(id.xy, 0)) != gB.Load(int3(id.xy, 0)))) gOut.Store(0, 1u);
}
)HLSL";

}  // namespace

bool DxgiCapture::createCompare(std::string* error) {
    ComPtr<ID3DBlob> code, err;
    if (FAILED(D3DCompile(kCompareCS, std::strlen(kCompareCS), "dxgi_compare", nullptr, nullptr, "main", "cs_5_0",
                          D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err)) ||
        FAILED(device_->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &compareCs_))) {
        if (error) *error = "DXGI karşılaştırma shader'ı derlenemedi";
        return false;
    }
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = 16;
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
    D3D11_UNORDERED_ACCESS_VIEW_DESC ud{};
    ud.Format = DXGI_FORMAT_R32_TYPELESS;
    ud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
    ud.Buffer.NumElements = 4;
    ud.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
    D3D11_BUFFER_DESC sd{};
    sd.ByteWidth = 16;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    D3D11_BUFFER_DESC cbd{};
    cbd.ByteWidth = 16;
    cbd.Usage = D3D11_USAGE_DEFAULT;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(device_->CreateBuffer(&bd, nullptr, &flagBuf_)) ||
        FAILED(device_->CreateUnorderedAccessView(flagBuf_.Get(), &ud, &flagUav_)) ||
        FAILED(device_->CreateBuffer(&sd, nullptr, &flagStaging_[0])) ||
        FAILED(device_->CreateBuffer(&sd, nullptr, &flagStaging_[1])) || FAILED(device_->CreateBuffer(&cbd, nullptr, &cb_))) {
        if (error) *error = "DXGI karşılaştırma kaynakları oluşturulamadı";
        return false;
    }
    return true;
}

// Any pixel of the window different from the previous game frame? (full comparison on the GPU, one uint read back)
bool DxgiCapture::changed(int cand) {
    Timer pt;
    const UINT zeros[4] = {0, 0, 0, 0};
    ctx_->ClearUnorderedAccessViewUint(flagUav_.Get(), zeros);
    const UINT size[4] = {static_cast<UINT>(cropW_), static_cast<UINT>(cropH_), 0, 0};
    ctx_->UpdateSubresource(cb_.Get(), 0, nullptr, size, 0, 0);
    ID3D11ShaderResourceView* srvs[2] = {cropSrv_[cand].Get(), cropSrv_[cand ^ 1].Get()};
    ID3D11UnorderedAccessView* uav = flagUav_.Get();
    ID3D11Buffer* cb = cb_.Get();
    ctx_->CSSetShader(compareCs_.Get(), nullptr, 0);
    ctx_->CSSetConstantBuffers(0, 1, &cb);
    ctx_->CSSetShaderResources(0, 2, srvs);
    ctx_->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
    ctx_->Dispatch(static_cast<UINT>((cropW_ + 15) / 16), static_cast<UINT>((cropH_ + 15) / 16), 1);
    ID3D11ShaderResourceView* nullSrv[2] = {};
    ID3D11UnorderedAccessView* nullUav = nullptr;
    ctx_->CSSetShaderResources(0, 2, nullSrv);
    ctx_->CSSetUnorderedAccessViews(0, 1, &nullUav, nullptr);
    D3D11_MAPPED_SUBRESOURCE ms{};
    const double now = nowSeconds();
    // Earlier frames' answers the GPU already has (read without waiting): a repeat switches to waiting checks.
    for (int k = 0; k < 2; ++k) {
        if (!stagingPending_[k]) continue;
        if (FAILED(ctx_->Map(flagStaging_[k].Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &ms))) continue;
        if (*static_cast<const uint32_t*>(ms.pData) == 0) lastRepeat_ = now;
        ctx_->Unmap(flagStaging_[k].Get(), 0);
        stagingPending_[k] = false;
    }
    const int slot = stagingIndex_;
    stagingIndex_ ^= 1;
    ctx_->CopyResource(flagStaging_[slot].Get(), flagBuf_.Get());
    stagingPending_[slot] = true;
    bool diff = true;
    if (now - lastRepeat_ < 2.0) {
        // Repeats were seen recently: wait for this frame's answer.
        if (SUCCEEDED(ctx_->Map(flagStaging_[slot].Get(), 0, D3D11_MAP_READ, 0, &ms))) {
            diff = *static_cast<const uint32_t*>(ms.pData) != 0;
            ctx_->Unmap(flagStaging_[slot].Get(), 0);
        }
        stagingPending_[slot] = false;
        if (!diff) lastRepeat_ = now;
    }
    probeMsSum_ += pt.ms();
    ++probeCount_;
    return diff;
}

bool DxgiCapture::start(ID3D11Device* device, HWND window, std::string* error, bool hdr) {
    stop();
    hdr_ = hdr;
    window_ = window;
    device_ = device;
    device_->GetImmediateContext(&ctx_);
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    qpcToSeconds_ = 1.0 / static_cast<double>(f.QuadPart);

    // The output must belong to the device's adapter (DuplicateOutput requirement).
    ComPtr<IDXGIDevice> dxgiDevice;
    ComPtr<IDXGIAdapter> adapter;
    if (FAILED(device_->QueryInterface(IID_PPV_ARGS(&dxgiDevice))) || FAILED(dxgiDevice->GetAdapter(&adapter))) {
        if (error) *error = "DXGI adaptörü alınamadı";
        return false;
    }
    const HMONITOR mon = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    for (UINT i = 0;; ++i) {
        ComPtr<IDXGIOutput> out;
        if (adapter->EnumOutputs(i, &out) == DXGI_ERROR_NOT_FOUND) break;
        DXGI_OUTPUT_DESC od{};
        out->GetDesc(&od);
        if (od.Monitor == mon) {
            out.As(&output_);
            desktop_ = od.DesktopCoordinates;
            break;
        }
    }
    if (!output_) {
        if (error) *error = "oyunun monitörü bu GPU'ya bağlı değil (DXGI çoğaltma kullanılamaz, WGC kullanın)";
        return false;
    }
    if (!createCompare(error)) return false;
    return duplicate(error);
}

bool DxgiCapture::duplicate(std::string* error) {
    dupl_.Reset();
    HRESULT hr = E_FAIL;
    if (hdr_) {
        // HDR desktop: duplicate in scRGB so highlights are not tone mapped to SDR.
        Microsoft::WRL::ComPtr<IDXGIOutput5> o5;
        const DXGI_FORMAT fmts[] = {DXGI_FORMAT_R16G16B16A16_FLOAT};
        if (SUCCEEDED(output_.As(&o5))) hr = o5->DuplicateOutput1(device_.Get(), 0, 1, fmts, &dupl_);
    } else {
        hr = output_->DuplicateOutput(device_.Get(), &dupl_);
    }
    if (FAILED(hr)) {
        if (error) {
            char b[160];
            std::snprintf(b, sizeof(b), "DuplicateOutput başarısız (0x%08lX)%s", static_cast<unsigned long>(hr),
                          hr == E_ACCESSDENIED ? ": güvenli masaüstü / UAC" : "");
            *error = b;
        }
        return false;
    }
    lost_ = false;
    return true;
}

void DxgiCapture::stop() {
    dupl_.Reset();
    output_.Reset();
    for (int i = 0; i < 2; ++i) {
        crop_[i].Reset();
        cropSrv_[i].Reset();
    }
    haveCrop_ = false;
    compareCs_.Reset();
    flagBuf_.Reset();
    flagUav_.Reset();
    flagStaging_[0].Reset();
    flagStaging_[1].Reset();
    stagingPending_[0] = stagingPending_[1] = false;
    cb_.Reset();
    ctx_.Reset();
    device_.Reset();
    cropW_ = cropH_ = 0;
}

bool DxgiCapture::acquire(Frame& out, int timeoutMs) {
    if (!IsWindow(window_)) {
        window_ = nullptr;
        lost_ = true;
        return false;
    }
    if (!dupl_ && !duplicate(nullptr)) return false;  // e.g. after a mode change: retry

    const ULONGLONG deadline = GetTickCount64() + static_cast<ULONGLONG>(std::max(0, timeoutMs));
    int skipped = 0;
    std::vector<uint8_t> meta;
    for (;;) {
        const int left = static_cast<int>(std::max<LONGLONG>(0, static_cast<LONGLONG>(deadline - GetTickCount64())));
        DXGI_OUTDUPL_FRAME_INFO info{};
        ComPtr<IDXGIResource> res;
        const HRESULT hr = dupl_->AcquireNextFrame(static_cast<UINT>(left), &info, &res);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) return false;
        if (hr == DXGI_ERROR_ACCESS_LOST || hr == DXGI_ERROR_INVALID_CALL) {
            dupl_.Reset();  // mode change / full-screen switch: recreate on the next call
            return false;
        }
        if (FAILED(hr)) return false;

        // Window area in output texture coordinates.
        const RECT wb = visibleWindowBounds(window_);
        RECT r{wb.left - desktop_.left, wb.top - desktop_.top, wb.right - desktop_.left, wb.bottom - desktop_.top};
        const LONG ow = desktop_.right - desktop_.left, oh = desktop_.bottom - desktop_.top;
        r.left = std::clamp<LONG>(r.left, 0, ow);
        r.right = std::clamp<LONG>(r.right, 0, ow);
        r.top = std::clamp<LONG>(r.top, 0, oh);
        r.bottom = std::clamp<LONG>(r.bottom, 0, oh);

        // Only frames that changed the window are game frames (the desktop also recomposes for the mouse,
        // other windows and our own overlay).
        bool touched = false;
        if (info.LastPresentTime.QuadPart != 0 && info.TotalMetadataBufferSize > 0) {
            meta.resize(info.TotalMetadataBufferSize);
            UINT size = 0;
            if (SUCCEEDED(dupl_->GetFrameMoveRects(static_cast<UINT>(meta.size()),
                                                   reinterpret_cast<DXGI_OUTDUPL_MOVE_RECT*>(meta.data()), &size))) {
                const auto* mv = reinterpret_cast<const DXGI_OUTDUPL_MOVE_RECT*>(meta.data());
                for (UINT i = 0; i < size / sizeof(DXGI_OUTDUPL_MOVE_RECT) && !touched; ++i)
                    touched = intersects(mv[i].DestinationRect, r);
            }
            if (!touched &&
                SUCCEEDED(dupl_->GetFrameDirtyRects(static_cast<UINT>(meta.size()), reinterpret_cast<RECT*>(meta.data()),
                                                    &size))) {
                const auto* dr = reinterpret_cast<const RECT*>(meta.data());
                for (UINT i = 0; i < size / sizeof(RECT) && !touched; ++i) touched = intersects(dr[i], r);
            }
        }
        if (!touched || r.right - r.left < 16 || r.bottom - r.top < 16) {
            dupl_->ReleaseFrame();
            if (info.LastPresentTime.QuadPart != 0) ++skipped;
            continue;
        }

        ComPtr<ID3D11Texture2D> desk;
        res.As(&desk);
        const int w = r.right - r.left, h = r.bottom - r.top;

        if (w != cropW_ || h != cropH_ || !crop_[0]) {
            D3D11_TEXTURE2D_DESC dd{};
            desk->GetDesc(&dd);
            D3D11_TEXTURE2D_DESC cd{};
            cd.Width = static_cast<UINT>(w);
            cd.Height = static_cast<UINT>(h);
            cd.MipLevels = 1;
            cd.ArraySize = 1;
            cd.Format = dd.Format;
            cd.SampleDesc.Count = 1;
            cd.Usage = D3D11_USAGE_DEFAULT;
            cd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            for (int i = 0; i < 2; ++i) {
                crop_[i].Reset();
                cropSrv_[i].Reset();
                if (FAILED(device_->CreateTexture2D(&cd, nullptr, &crop_[i])) ||
                    FAILED(device_->CreateShaderResourceView(crop_[i].Get(), nullptr, &cropSrv_[i]))) {
                    dupl_->ReleaseFrame();
                    return false;
                }
            }
            cropW_ = w;
            cropH_ = h;
            haveCrop_ = false;
        }
        // Copy into the slot the consumer does not hold, then compare it with the previous game frame.
        const int cand = cropIndex_ ^ 1;
        const D3D11_BOX box{static_cast<UINT>(r.left), static_cast<UINT>(r.top), 0, static_cast<UINT>(r.right),
                            static_cast<UINT>(r.bottom), 1};
        ctx_->CopySubresourceRegion(crop_[cand].Get(), 0, 0, 0, 0, desk.Get(), 0, &box);
        dupl_->ReleaseFrame();  // release right away: holding the frame stalls DWM
        if (haveCrop_ && !changed(cand)) {
            ++skipped;  // same window content (our overlay or another window recomposed the desktop)
            continue;
        }
        cropIndex_ = cand;
        haveCrop_ = true;

        out.texture = crop_[cropIndex_];
        out.width = w;
        out.height = h;
        out.time = static_cast<double>(info.LastPresentTime.QuadPart) * qpcToSeconds_;
        // AccumulatedFrames counts every desktop update (mouse, other windows, our overlay), not game frames:
        // reporting it would make the pacer divide the real interval. Game frames lost here are unknown.
        out.dropped = 0;
        (void)skipped;
        return true;
    }
}

}  // namespace gfg::live

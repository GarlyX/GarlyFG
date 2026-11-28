#include "live/dxgi_capture.hpp"

#include <algorithm>
#include <vector>

#include "garlyfg/timer.hpp"
#include "live/overlay_presenter.hpp"

namespace gfg::live {

namespace {

bool intersects(const RECT& a, const RECT& b) {
    return a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
}

}  // namespace

bool DxgiCapture::start(ID3D11Device* device, HWND window, std::string* error) {
    stop();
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
    return duplicate(error);
}

bool DxgiCapture::duplicate(std::string* error) {
    dupl_.Reset();
    const HRESULT hr = output_->DuplicateOutput(device_.Get(), &dupl_);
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
    crop_[0].Reset();
    crop_[1].Reset();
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

        // Did the window content really change? (8x8 grid of sample pixels vs. the previous frame)
        {
            Timer pt;
            if (!probe_) {
                D3D11_TEXTURE2D_DESC dd{};
                desk->GetDesc(&dd);
                D3D11_TEXTURE2D_DESC pd{};
                pd.Width = kSamples;
                pd.Height = 1;
                pd.MipLevels = 1;
                pd.ArraySize = 1;
                pd.Format = dd.Format;
                pd.SampleDesc.Count = 1;
                pd.Usage = D3D11_USAGE_STAGING;
                pd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                if (FAILED(device_->CreateTexture2D(&pd, nullptr, &probe_))) {
                    dupl_->ReleaseFrame();
                    return false;
                }
            }
            for (int i = 0; i < kSamples; ++i) {
                const UINT sx = static_cast<UINT>(r.left + (2 * (i % 8) + 1) * w / 16);
                const UINT sy = static_cast<UINT>(r.top + (2 * (i / 8) + 1) * h / 16);
                const D3D11_BOX b{sx, sy, 0, sx + 1, sy + 1, 1};
                ctx_->CopySubresourceRegion(probe_.Get(), 0, static_cast<UINT>(i), 0, 0, desk.Get(), 0, &b);
            }
            D3D11_MAPPED_SUBRESOURCE ms{};
            bool same = false;
            if (SUCCEEDED(ctx_->Map(probe_.Get(), 0, D3D11_MAP_READ, 0, &ms))) {
                const auto* px = static_cast<const uint32_t*>(ms.pData);
                same = haveProbe_ && std::equal(px, px + kSamples, lastProbe_);
                std::copy(px, px + kSamples, lastProbe_);
                haveProbe_ = true;
                ctx_->Unmap(probe_.Get(), 0);
            }
            probeMsSum_ += pt.ms();
            ++probeCount_;
            if (same) {
                dupl_->ReleaseFrame();
                ++skipped;
                continue;
            }
        }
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
            for (auto& c : crop_) {
                c.Reset();
                if (FAILED(device_->CreateTexture2D(&cd, nullptr, &c))) {
                    dupl_->ReleaseFrame();
                    return false;
                }
            }
            cropW_ = w;
            cropH_ = h;
        }
        cropIndex_ ^= 1;
        const D3D11_BOX box{static_cast<UINT>(r.left), static_cast<UINT>(r.top), 0, static_cast<UINT>(r.right),
                            static_cast<UINT>(r.bottom), 1};
        ctx_->CopySubresourceRegion(crop_[cropIndex_].Get(), 0, 0, 0, 0, desk.Get(), 0, &box);
        dupl_->ReleaseFrame();  // release right away: holding the frame stalls DWM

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

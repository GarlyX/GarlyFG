#include "live/wgc_capture.hpp"

// Classic COM interop must be visible before winrt/base.h.
#include <unknwn.h>
#include <inspectable.h>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <winrt/Windows.Graphics.DirectX.h>

#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>

namespace gfg::live {

namespace wgc = winrt::Windows::Graphics::Capture;
namespace wd3d = winrt::Windows::Graphics::DirectX::Direct3D11;
using winrt::Windows::Graphics::SizeInt32;
using winrt::Windows::Graphics::DirectX::DirectXPixelFormat;

namespace {

std::string narrow(const winrt::hstring& w) { return winrt::to_string(w); }

std::string describe(const winrt::hresult_error& e) {
    char code[16];
    std::snprintf(code, sizeof(code), "0x%08X", static_cast<unsigned>(e.code().value));
    std::string msg = narrow(e.message());
    return std::string(code) + (msg.empty() ? "" : " " + msg);
}

}  // namespace

struct WgcCapture::Impl {
    wd3d::IDirect3DDevice device{nullptr};
    wgc::GraphicsCaptureItem item{nullptr};
    wgc::Direct3D11CaptureFramePool pool{nullptr};
    wgc::GraphicsCaptureSession session{nullptr};
    wgc::Direct3D11CaptureFramePool::FrameArrived_revoker arrivedRevoker;
    wgc::GraphicsCaptureItem::Closed_revoker closedRevoker;
    wgc::Direct3D11CaptureFrame current{nullptr};
    SizeInt32 poolSize{0, 0};
    HANDLE event = nullptr;
    int bufferCount = 2;
    DirectXPixelFormat format = DirectXPixelFormat::B8G8R8A8UIntNormalized;
    std::atomic<bool> closed{false};

    ~Impl() {
        if (event) CloseHandle(event);
    }
};

WgcCapture::WgcCapture() = default;
WgcCapture::~WgcCapture() { stop(); }

bool WgcCapture::start(ID3D11Device* device, HWND window, std::string* error, int bufferCount, bool hdr) {
    return startItem(device, window, nullptr, error, bufferCount, hdr);
}

bool WgcCapture::startMonitor(ID3D11Device* device, HMONITOR monitor, std::string* error, int bufferCount) {
    return startItem(device, nullptr, monitor, error, bufferCount);
}

bool WgcCapture::startItem(ID3D11Device* device, HWND window, HMONITOR monitor, std::string* error,
                           int bufferCount, bool hdr) {
    stop();
    try {
        // Keep the process MTA alive for good: every live session runs on its own thread, and when the last MTA
        // thread exits COM tears the apartment down - C++/WinRT's cached activation factories then dangle and the
        // next session (game mode toggled off and on) crashes in GraphicsCaptureSession::IsSupported().
        static const bool mtaPinned = [] {
            CO_MTA_USAGE_COOKIE cookie{};
            return SUCCEEDED(CoIncrementMTAUsage(&cookie));  // never decremented: lives until the process exits
        }();
        (void)mtaPinned;
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
        } catch (const winrt::hresult_error&) {
            // Already initialized on this thread (possibly as STA): fine for a free-threaded pool.
        }
        if (!wgc::GraphicsCaptureSession::IsSupported()) {
            if (error) *error = "Windows.Graphics.Capture bu sistemde desteklenmiyor (Windows 10 1903+ gerekli)";
            return false;
        }
        auto impl = std::make_unique<Impl>();
        impl->event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        impl->bufferCount = std::max(1, bufferCount);
        impl->format = hdr ? DirectXPixelFormat::R16G16B16A16Float : DirectXPixelFormat::B8G8R8A8UIntNormalized;

        Microsoft::WRL::ComPtr<IDXGIDevice> dxgi;
        winrt::check_hresult(device->QueryInterface(IID_PPV_ARGS(&dxgi)));
        winrt::com_ptr<::IInspectable> inspectable;
        winrt::check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgi.Get(), inspectable.put()));
        impl->device = inspectable.as<wd3d::IDirect3DDevice>();

        auto interop = winrt::get_activation_factory<wgc::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
        if (monitor)
            winrt::check_hresult(interop->CreateForMonitor(monitor, winrt::guid_of<wgc::GraphicsCaptureItem>(),
                                                           winrt::put_abi(impl->item)));
        else
            winrt::check_hresult(interop->CreateForWindow(window, winrt::guid_of<wgc::GraphicsCaptureItem>(),
                                                          winrt::put_abi(impl->item)));
        impl->poolSize = impl->item.Size();
        impl->pool = wgc::Direct3D11CaptureFramePool::CreateFreeThreaded(
            impl->device, impl->format, impl->bufferCount, impl->poolSize);

        Impl* raw = impl.get();
        impl->arrivedRevoker = impl->pool.FrameArrived(winrt::auto_revoke, [raw](auto&&, auto&&) { SetEvent(raw->event); });
        impl->closedRevoker = impl->item.Closed(winrt::auto_revoke, [raw](auto&&, auto&&) {
            raw->closed = true;
            SetEvent(raw->event);
        });

        impl->session = impl->pool.CreateCaptureSession(impl->item);
        // Optional properties: missing on older Windows builds, so failures are ignored.
        try { impl->session.IsCursorCaptureEnabled(false); } catch (...) {}
        try { impl->session.IsBorderRequired(false); } catch (...) {}
        try {
            impl->session.MinUpdateInterval(
                std::chrono::duration_cast<winrt::Windows::Foundation::TimeSpan>(std::chrono::milliseconds(1)));
        } catch (...) {}
        impl->session.StartCapture();
        impl_ = std::move(impl);
        return true;
    } catch (const winrt::hresult_error& e) {
        if (error) *error = "pencere yakalama başlatılamadı: " + describe(e);
    } catch (const std::exception& e) {
        if (error) *error = std::string("pencere yakalama başlatılamadı: ") + e.what();
    }
    return false;
}

void WgcCapture::stop() {
    if (!impl_) return;
    try {
        impl_->arrivedRevoker.revoke();
        impl_->closedRevoker.revoke();
        if (impl_->current) impl_->current.Close();
        if (impl_->session) impl_->session.Close();
        if (impl_->pool) impl_->pool.Close();
    } catch (...) {
    }
    impl_.reset();
}

void WgcCapture::release() {
    if (impl_ && impl_->current) {
        try { impl_->current.Close(); } catch (...) {}
        impl_->current = nullptr;
    }
}

bool WgcCapture::closed() const { return !impl_ || impl_->closed.load(); }

bool WgcCapture::acquireNewer(Frame& out, int timeoutMs) {
    if (!impl_ || !impl_->current) return false;
    try {
        // The pool has a free buffer again (all but the current frame were returned), so the game's next frame lands
        // in it. The event may still be set from an earlier frame: wait until the deadline, not just once.
        const ULONGLONG until = GetTickCount64() + static_cast<ULONGLONG>(std::max(0, timeoutMs));
        wgc::Direct3D11CaptureFrame next = impl_->pool.TryGetNextFrame();
        while (!next) {
            const ULONGLONG now = GetTickCount64();
            if (now >= until) return false;
            WaitForSingleObject(impl_->event, static_cast<DWORD>(until - now));
            next = impl_->pool.TryGetNextFrame();
        }
        int dropped = out.dropped;
        for (auto more = impl_->pool.TryGetNextFrame(); more; more = impl_->pool.TryGetNextFrame()) {
            next.Close();
            next = more;
            ++dropped;
        }
        const SizeInt32 size = next.ContentSize();
        if (size.Width != impl_->poolSize.Width || size.Height != impl_->poolSize.Height) {
            impl_->poolSize = size;
            impl_->pool.Recreate(impl_->device, impl_->format, impl_->bufferCount, size);
        }
        auto access = next.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
        Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
        winrt::check_hresult(access->GetInterface(IID_PPV_ARGS(&tex)));
        D3D11_TEXTURE2D_DESC d{};
        tex->GetDesc(&d);
        release();  // the stale frame goes back to the pool
        out.texture = tex;
        out.width = std::min(static_cast<int>(d.Width), size.Width);
        out.height = std::min(static_cast<int>(d.Height), size.Height);
        out.time = static_cast<double>(next.SystemRelativeTime().count()) / 1e7;
        out.dropped = dropped + 1;  // the stale frame is skipped too
        impl_->current = next;
        return out.width > 0 && out.height > 0;
    } catch (...) {
        return false;
    }
}

bool WgcCapture::acquire(Frame& out, int timeoutMs, bool newestOnly) {
    if (!impl_) return false;
    release();
    try {
        auto frame = impl_->pool.TryGetNextFrame();
        if (!frame) {
            WaitForSingleObject(impl_->event, static_cast<DWORD>(timeoutMs));
            frame = impl_->pool.TryGetNextFrame();
            if (!frame) return false;
        }
        out.dropped = 0;
        for (auto next = newestOnly ? impl_->pool.TryGetNextFrame() : wgc::Direct3D11CaptureFrame{nullptr}; next;
             next = impl_->pool.TryGetNextFrame()) {
            frame.Close();
            frame = next;
            ++out.dropped;
        }
        const SizeInt32 size = frame.ContentSize();
        if (size.Width != impl_->poolSize.Width || size.Height != impl_->poolSize.Height) {
            // Window resized: future frames use the new size (this frame stays valid).
            impl_->poolSize = size;
            impl_->pool.Recreate(impl_->device, impl_->format, impl_->bufferCount, size);
        }
        auto access = frame.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
        out.texture.Reset();
        winrt::check_hresult(access->GetInterface(IID_PPV_ARGS(&out.texture)));
        D3D11_TEXTURE2D_DESC d{};
        out.texture->GetDesc(&d);
        out.width = std::min(static_cast<int>(d.Width), size.Width);
        out.height = std::min(static_cast<int>(d.Height), size.Height);
        out.time = static_cast<double>(frame.SystemRelativeTime().count()) / 1e7;
        impl_->current = frame;
        return out.width > 0 && out.height > 0;
    } catch (...) {
        return false;
    }
}

}  // namespace gfg::live

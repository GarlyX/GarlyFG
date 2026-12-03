// Phase 1 measurement helpers: window recording (corpus) and flash based end-to-end latency.

#include <windows.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "garlyfg/evaluation.hpp"
#include "garlyfg/live.hpp"
#include "garlyfg/timer.hpp"
#include "live/overlay_presenter.hpp"
#include "live/wgc_capture.hpp"

namespace gfg {

namespace {

using Microsoft::WRL::ComPtr;

bool createDevice(ComPtr<ID3D11Device>& dev, ComPtr<ID3D11DeviceContext>& ctx, std::string* error) {
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    const HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                         levels, 2, D3D11_SDK_VERSION, &dev, nullptr, &ctx);
    if (FAILED(hr)) {
        if (error) *error = "D3D11 cihazı oluşturulamadı";
        return false;
    }
    return true;
}

// Copies `box` of a BGRA texture to the CPU (staging texture is (re)created as needed).
bool readback(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11Texture2D* src, const D3D11_BOX& box,
              ComPtr<ID3D11Texture2D>& staging, std::vector<uint8_t>& bgra, int& w, int& h) {
    w = static_cast<int>(box.right - box.left);
    h = static_cast<int>(box.bottom - box.top);
    D3D11_TEXTURE2D_DESC sd{};
    if (staging) staging->GetDesc(&sd);
    if (!staging || static_cast<int>(sd.Width) != w || static_cast<int>(sd.Height) != h) {
        D3D11_TEXTURE2D_DESC d{};
        src->GetDesc(&d);
        d.Width = static_cast<UINT>(w);
        d.Height = static_cast<UINT>(h);
        d.MipLevels = 1;
        d.ArraySize = 1;
        d.Usage = D3D11_USAGE_STAGING;
        d.BindFlags = 0;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        d.MiscFlags = 0;
        staging.Reset();
        if (FAILED(dev->CreateTexture2D(&d, nullptr, &staging))) return false;
    }
    ctx->CopySubresourceRegion(staging.Get(), 0, 0, 0, 0, src, 0, &box);
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m))) return false;
    bgra.resize(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y)
        std::memcpy(bgra.data() + static_cast<size_t>(y) * w * 4, static_cast<const uint8_t*>(m.pData) + y * m.RowPitch,
                    static_cast<size_t>(w) * 4);
    ctx->Unmap(staging.Get(), 0);
    return true;
}

}  // namespace

// A 64x64 fully transparent layer on the game's corner that presents every refresh. Windows.Graphics.Capture missed
// frames of a game presenting without composition (independent flip): The Outlast Trials capped at 60 FPS read 35-58
// FPS here while the DXGI Present events (ETW) counted 60.1 per second, and with GarlyFG's overlay presenting on top
// this same measurement read 60.5. A static window was not enough; a presenting one makes DWM compose every game
// frame, as in game mode, so the baseline is taken under the same condition as game mode. (The cost of losing
// independent flip itself is not in this baseline: on that game ETW showed 60.1 without and 60.0 with GarlyFG.)
class CompositionProbe {
public:
    CompositionProbe(ID3D11Device* device, HWND target) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"GarlyFGCompositionProbe";
        RegisterClassExW(&wc);
        const RECT r = live::visibleWindowBounds(target);
        hwnd_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT |
                                    WS_EX_NOREDIRECTIONBITMAP,
                                wc.lpszClassName, L"", WS_POPUP, r.left, r.top, 64, 64, nullptr, nullptr, wc.hInstance,
                                nullptr);
        if (!hwnd_) return;
        ComPtr<IDXGIDevice> dxgiDevice;
        ComPtr<IDXGIAdapter> adapter;
        ComPtr<IDXGIFactory2> factory;
        if (FAILED(device->QueryInterface(IID_PPV_ARGS(&dxgiDevice))) || FAILED(dxgiDevice->GetAdapter(&adapter)) ||
            FAILED(adapter->GetParent(IID_PPV_ARGS(&factory))))
            return;
        DXGI_SWAP_CHAIN_DESC1 sd{};
        sd.Width = sd.Height = 64;
        sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        sd.SampleDesc.Count = 1;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.BufferCount = 2;
        sd.Scaling = DXGI_SCALING_STRETCH;
        sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        sd.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
        ComPtr<ID3D11Texture2D> back;
        if (FAILED(factory->CreateSwapChainForComposition(device, &sd, nullptr, &swap_)) ||
            FAILED(DCompositionCreateDevice(dxgiDevice.Get(), IID_PPV_ARGS(&dcomp_))) ||
            FAILED(dcomp_->CreateTargetForHwnd(hwnd_, TRUE, &target_)) || FAILED(dcomp_->CreateVisual(&visual_)) ||
            FAILED(visual_->SetContent(swap_.Get())) || FAILED(target_->SetRoot(visual_.Get())) ||
            FAILED(dcomp_->Commit()) || FAILED(swap_->GetBuffer(0, IID_PPV_ARGS(&back))) ||
            FAILED(device->CreateRenderTargetView(back.Get(), nullptr, &rtv_))) {
            swap_.Reset();
            return;
        }
        device->GetImmediateContext(&ctx_);
        ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    }
    ~CompositionProbe() {
        rtv_.Reset();
        swap_.Reset();
        if (hwnd_) DestroyWindow(hwnd_);
    }
    // One transparent frame, at most once per ~4 ms.
    void present() {
        if (!swap_) return;
        MSG m;
        while (PeekMessageW(&m, hwnd_, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        const double now = nowSeconds();
        if (now - last_ < 0.004) return;
        last_ = now;
        // D3D11 flip model: buffer 0 is always the current back buffer. Premultiplied zero = invisible.
        const float clear[4] = {0, 0, 0, 0};
        ctx_->ClearRenderTargetView(rtv_.Get(), clear);
        swap_->Present(0, 0);
    }

private:
    HWND hwnd_ = nullptr;
    ComPtr<IDXGISwapChain1> swap_;
    ComPtr<IDCompositionDevice> dcomp_;
    ComPtr<IDCompositionTarget> target_;
    ComPtr<IDCompositionVisual> visual_;
    ComPtr<ID3D11RenderTargetView> rtv_;
    ComPtr<ID3D11DeviceContext> ctx_;
    double last_ = 0.0;
};

bool measureWindowFps(uintptr_t hwnd, double seconds, std::vector<double>& perSecond, std::string* error,
                      std::vector<double>* worstGapMs) {
    perSecond.clear();
    if (worstGapMs) worstGapMs->clear();
    double lastFrame = 0.0, worst = 0.0;
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    if (!createDevice(dev, ctx, error)) return false;
    live::WgcCapture cap;
    if (!cap.start(dev.Get(), reinterpret_cast<HWND>(hwnd), error, 2)) return false;
    CompositionProbe probe(dev.Get(), reinterpret_cast<HWND>(hwnd));
    Sleep(300);  // let DWM switch the game to composition
    const double start = nowSeconds();
    double windowStart = start;
    uint64_t frames = 0;
    while (nowSeconds() - start < seconds) {
        probe.present();
        live::WgcCapture::Frame f;
        if (cap.acquire(f, 4, true)) {
            frames += 1 + static_cast<uint64_t>(f.dropped);
            if (lastFrame > 0.0 && f.dropped == 0) worst = std::max(worst, (f.time - lastFrame) * 1000.0);
            lastFrame = f.time;
            cap.release();
        } else if (cap.closed()) {
            break;
        }
        const double now = nowSeconds();
        if (now - windowStart >= 1.0) {
            perSecond.push_back(frames / (now - windowStart));
            if (worstGapMs) worstGapMs->push_back(worst);
            worst = 0.0;
            frames = 0;
            windowStart = now;
        }
    }
    return true;
}

bool recordWindow(uintptr_t hwnd, int frames, Corpus& out, std::string* error, int timeoutMs) {
    out = Corpus{};
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    if (!createDevice(dev, ctx, error)) return false;
    live::WgcCapture cap;
    // Deep pool so a slow readback never forces Windows to drop frames.
    if (!cap.start(dev.Get(), reinterpret_cast<HWND>(hwnd), error, 8)) return false;
    ComPtr<ID3D11Texture2D> staging;
    std::vector<uint8_t> bgra;
    const double deadline = nowSeconds() + timeoutMs / 1000.0;
    int w0 = 0, h0 = 0;
    while (static_cast<int>(out.frames.size()) < frames && nowSeconds() < deadline) {
        live::WgcCapture::Frame f;
        if (!cap.acquire(f, 100, false)) {
            if (cap.closed()) break;
            continue;
        }
        if (w0 == 0) {
            w0 = f.width;
            h0 = f.height;
        }
        if (f.width != w0 || f.height != h0) {  // resized mid-recording: stop, the corpus must be uniform
            cap.release();
            break;
        }
        const D3D11_BOX box{0, 0, 0, static_cast<UINT>(f.width), static_cast<UINT>(f.height), 1};
        int w = 0, h = 0;
        if (!readback(dev.Get(), ctx.Get(), f.texture.Get(), box, staging, bgra, w, h)) {
            if (error) *error = "kare okunamadı";
            return false;
        }
        cap.release();
        ImageRGBA8 img(w, h);
        for (size_t i = 0; i < img.pixels.size(); i += 4) {
            img.pixels[i] = bgra[i + 2];
            img.pixels[i + 1] = bgra[i + 1];
            img.pixels[i + 2] = bgra[i];
            img.pixels[i + 3] = 255;
        }
        out.frames.push_back(std::move(img));
        out.times.push_back(f.time);
    }
    cap.stop();
    if (out.frames.empty()) {
        if (error) *error = "hiç kare yakalanamadı (pencere küçültülmüş ya da içerik değişmiyor olabilir)";
        return false;
    }
    return true;
}

bool recordScreen(uintptr_t hwnd, int frames, Corpus& out, std::string* error, int timeoutMs) {
    out = Corpus{};
    const HWND target = reinterpret_cast<HWND>(hwnd);
    const HMONITOR mon = MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) {
        if (error) *error = "monitör bilgisi alınamadı";
        return false;
    }
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    if (!createDevice(dev, ctx, error)) return false;
    live::WgcCapture cap;
    if (!cap.startMonitor(dev.Get(), mon, error, 8)) return false;
    ComPtr<ID3D11Texture2D> staging;
    std::vector<uint8_t> bgra;
    const double deadline = nowSeconds() + timeoutMs / 1000.0;
    while (static_cast<int>(out.frames.size()) < frames && nowSeconds() < deadline) {
        live::WgcCapture::Frame f;
        if (!cap.acquire(f, 100, false)) {
            if (cap.closed()) break;
            continue;
        }
        // The window's area on the monitor (bounds as WGC / the overlay use them).
        const RECT wb = live::visibleWindowBounds(target);
        const LONG l = std::clamp<LONG>(wb.left - mi.rcMonitor.left, 0, f.width - 1);
        const LONG t = std::clamp<LONG>(wb.top - mi.rcMonitor.top, 0, f.height - 1);
        const LONG r = std::clamp<LONG>(wb.right - mi.rcMonitor.left, l + 1, f.width);
        const LONG b = std::clamp<LONG>(wb.bottom - mi.rcMonitor.top, t + 1, f.height);
        const D3D11_BOX box{static_cast<UINT>(l), static_cast<UINT>(t), 0, static_cast<UINT>(r), static_cast<UINT>(b), 1};
        int w = 0, h = 0;
        if (!readback(dev.Get(), ctx.Get(), f.texture.Get(), box, staging, bgra, w, h)) {
            if (error) *error = "kare okunamadı";
            return false;
        }
        cap.release();
        if (!out.frames.empty() && (w != out.frames.front().width || h != out.frames.front().height)) break;
        ImageRGBA8 img(w, h);
        for (size_t i = 0; i < img.pixels.size(); i += 4) {
            img.pixels[i] = bgra[i + 2];
            img.pixels[i + 1] = bgra[i + 1];
            img.pixels[i + 2] = bgra[i];
            img.pixels[i + 3] = 255;
        }
        out.frames.push_back(std::move(img));
        out.times.push_back(f.time);
    }
    cap.stop();
    if (out.frames.empty()) {
        if (error) *error = "ekrandan kare yakalanamadı";
        return false;
    }
    return true;
}

bool measureFlashLatency(uintptr_t hwnd, const std::string& flashLog, double seconds, LatencyReport& out,
                         std::string* error) {
    out = LatencyReport{};
    const HWND target = reinterpret_cast<HWND>(hwnd);
    const HMONITOR mon = MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) {
        if (error) *error = "monitör bilgisi alınamadı";
        return false;
    }
    // Probe a 32x32 square in the middle of the window, in monitor texture coordinates.
    const RECT wr = live::visibleWindowBounds(target);
    const int cx = (wr.left + wr.right) / 2 - mi.rcMonitor.left;
    const int cy = (wr.top + wr.bottom) / 2 - mi.rcMonitor.top;
    const D3D11_BOX box{static_cast<UINT>(std::max(0, cx - 16)), static_cast<UINT>(std::max(0, cy - 16)), 0,
                        static_cast<UINT>(std::max(0, cx - 16) + 32), static_cast<UINT>(std::max(0, cy - 16) + 32), 1};

    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    if (!createDevice(dev, ctx, error)) return false;
    live::WgcCapture cap;
    if (!cap.startMonitor(dev.Get(), mon, error, 3)) return false;
    ComPtr<ID3D11Texture2D> staging;
    std::vector<uint8_t> bgra;
    std::vector<double> detections;
    bool bright = false;
    // Warm-up: the first second (capture start, a pipeline still spinning up) is not measured.
    const double measureFrom = nowSeconds() + 1.0;
    const double end = nowSeconds() + seconds;
    while (nowSeconds() < end) {
        live::WgcCapture::Frame f;
        if (!cap.acquire(f, 50, false)) continue;
        if (static_cast<int>(box.right) > f.width || static_cast<int>(box.bottom) > f.height) {
            cap.release();
            continue;
        }
        int w = 0, h = 0;
        const bool ok = readback(dev.Get(), ctx.Get(), f.texture.Get(), box, staging, bgra, w, h);
        const double t = f.time;
        cap.release();
        if (!ok) continue;
        double sum = 0;
        for (size_t i = 0; i < bgra.size(); i += 4) sum += 0.0722 * bgra[i] + 0.7152 * bgra[i + 1] + 0.2126 * bgra[i + 2];
        const double luma = sum / (bgra.size() / 4);
        // Hysteresis: the test scene never gets close to white over a whole 32x32 area.
        if (!bright && luma > 235.0) {
            bright = true;
            if (t >= measureFrom) detections.push_back(t);
        } else if (bright && luma < 180.0) {
            bright = false;
        }
    }
    cap.stop();

    std::vector<double> flashes;
    {
        std::ifstream in(flashLog);
        double v = 0;
        while (in >> v) flashes.push_back(v);
    }
    if (flashes.empty()) {
        if (error) *error = "flaş günlüğü boş: " + flashLog + " (fg_testwindow --flash N --flash-log ile)";
        return false;
    }
    std::sort(flashes.begin(), flashes.end());
    std::vector<double> lat;
    for (double d : detections) {
        auto it = std::upper_bound(flashes.begin(), flashes.end(), d);
        if (it == flashes.begin()) {
            ++out.unmatched;
            continue;
        }
        const double ms = (d - *(it - 1)) * 1000.0;
        if (ms < 0 || ms > 500) {
            ++out.unmatched;
            continue;
        }
        lat.push_back(ms);
    }
    if (lat.empty()) {
        if (error) *error = "ekranda flaş algılanamadı (pencere önde mi? overlay açık mı?)";
        return false;
    }
    std::sort(lat.begin(), lat.end());
    out.samples = static_cast<int>(lat.size());
    double s = 0;
    for (double v : lat) s += v;
    out.meanMs = s / lat.size();
    out.medianMs = lat[lat.size() / 2];
    out.p95Ms = lat[std::min(lat.size() - 1, static_cast<size_t>(lat.size() * 0.95))];
    out.minMs = lat.front();
    out.maxMs = lat.back();
    return true;
}

}  // namespace gfg

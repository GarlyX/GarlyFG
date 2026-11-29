#pragma once
// fg_testwindow's game-like presentation: a D3D11 flip-model swap chain (what games use, so capture and DWM see the
// same path as with a game) plus a configurable GPU load. A game keeps the GPU busy for most of each frame, which
// delays everything else on the GPU (GarlyFG's motion estimation, interpolation and Present); the load reproduces
// that: a compute shader runs every frame for a share of the frame interval, measured with timestamp queries and
// calibrated during the first seconds, then kept fixed (like a game's fixed amount of work per frame).

#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <cstdint>
#include <string>

class GpuPresenter {
public:
    // loadShare: GPU work per frame as a share of 1 / fps (0 = none).
    bool start(HWND hwnd, int width, int height, double fps, double loadShare, std::string* error);
    // Uploads the RGBA8 image, runs the frame's GPU load and presents (sync interval 0, like a game without V-Sync).
    void present(const uint8_t* rgba, int rowPitch);
    double loadMs() const { return lastLoadMs_; }  // GPU time of the load, measured a few frames late
    double targetMs() const { return targetMs_; }
    bool calibrated() const { return frozen_; }

private:
    template <class T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;
    void collect();
    ComPtr<ID3D11Device> dev_;
    ComPtr<ID3D11DeviceContext> ctx_;
    ComPtr<IDXGISwapChain1> swap_;
    ComPtr<ID3D11Texture2D> upload_;
    ComPtr<ID3D11ComputeShader> cs_;
    ComPtr<ID3D11Texture2D> scratch_;
    ComPtr<ID3D11UnorderedAccessView> scratchUav_;
    ComPtr<ID3D11Buffer> cb_;
    struct Timing {
        ComPtr<ID3D11Query> disjoint, begin, end;
        bool pending = false;
    };
    Timing timing_[4];
    int timingIndex_ = 0;
    int width_ = 0, height_ = 0;
    double targetMs_ = 0.0, lastLoadMs_ = 0.0;
    double iterations_ = 64.0;
    double startTime_ = 0.0;
    bool frozen_ = false;
};

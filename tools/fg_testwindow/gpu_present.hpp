#pragma once
// fg_testwindow's game-like presentation: a D3D11 flip-model swap chain (what games use, so capture and DWM see the
// same path as with a game), the game3d scene rendered on the GPU (d3d11/game3d_gpu) and a configurable GPU load.
// A game keeps the GPU busy for most of each frame, which delays everything else on the GPU (GarlyFG's motion
// estimation, interpolation and Present). The total GPU time per frame (rendering + an extra compute load) is
// calibrated to a share of the frame interval during the first seconds, then kept fixed (like a game's fixed
// amount of work per frame).

#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <cstdint>
#include <string>

#include "d3d11/game3d_gpu.hpp"

class GpuPresenter {
public:
    // loadShare: GPU work per frame as a share of 1 / fps (0 = no extra load).
    bool start(HWND hwnd, int width, int height, double fps, double loadShare, std::string* error);
    // Game3D on the GPU (presentGame); without it only CPU images can be presented.
    bool startGame(const gfg::Game3D& scene, std::string* error);
    // Uploads the RGBA8 image, runs the frame's GPU load and presents.
    void present(const uint8_t* rgba, int rowPitch);
    // Renders the scene on the GPU, runs the extra load and presents.
    void presentGame(const gfg::Game3DGpu::View& view);
    double loadMs() const { return lastLoadMs_; }      // extra load's GPU time, measured a few frames late
    double renderMs() const { return lastRenderMs_; }  // scene rendering's GPU time
    double targetMs() const { return targetMs_; }
    bool calibrated() const { return frozen_; }

private:
    template <class T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;
    void collect();
    void beginFrame();
    void runLoad();
    void endFrame(ID3D11Texture2D* source);
    ComPtr<ID3D11Device> dev_;
    ComPtr<ID3D11DeviceContext> ctx_;
    ComPtr<IDXGISwapChain1> swap_;
    ComPtr<ID3D11Texture2D> upload_;
    ComPtr<ID3D11Texture2D> render_;
    ComPtr<ID3D11UnorderedAccessView> renderUav_;
    gfg::Game3DGpu game_;
    bool haveGame_ = false;
    ComPtr<ID3D11ComputeShader> cs_;
    ComPtr<ID3D11Texture2D> scratch_;
    ComPtr<ID3D11UnorderedAccessView> scratchUav_;
    ComPtr<ID3D11Buffer> cb_;
    struct Timing {
        ComPtr<ID3D11Query> disjoint, begin, mid, end;
        bool pending = false;
    };
    Timing timing_[4];
    Timing* current_ = nullptr;
    int timingIndex_ = 0;
    int width_ = 0, height_ = 0;
    double targetMs_ = 0.0, lastLoadMs_ = 0.0, lastRenderMs_ = 0.0;
    double iterations_ = 64.0;
    double startTime_ = 0.0;
    bool frozen_ = false;
};

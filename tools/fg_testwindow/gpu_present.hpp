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
#include <vector>

#include "d3d11/game3d_gpu.hpp"
#include "ui_canvas.hpp"

class GpuPresenter {
public:
    // loadShare: GPU work per frame as a share of 1 / fps (0 = no extra load).
    bool start(HWND hwnd, int width, int height, double fps, double loadShare, std::string* error);
    // Game3D on the GPU (presentGame); without it only CPU images can be presented.
    bool startGame(const gfg::Game3D& scene, std::string* error);
    // Uploads the RGBA8 image, runs the frame's GPU load and presents.
    void present(const uint8_t* rgba, int rowPitch);
    // Renders the scene on the GPU with the UI layer (uploadUi), runs the extra load and presents.
    void presentGame(const gfg::Game3DGpu::View& view);
    // Uploads the UI layer's changed rectangles (same size as the render target).
    void uploadUi(UiCanvas& ui);
    // The last frame rendered by presentGame (RGBA8, render size): screenshots, recordings.
    bool readLastFrame(std::vector<uint8_t>& rgba);
    // Game mode: new swap chain / render size (window resized, fullscreen, render scale).
    bool resize(int width, int height, std::string* error);
    void setVsync(bool on) { vsync_ = on; }
    // New GPU load target (share of 1 / fps); the extra work is calibrated again for 2 s.
    void setLoad(double fps, double loadShare);
    int width() const { return width_; }
    int height() const { return height_; }
    double loadMs() const { return lastLoadMs_; }      // extra load's GPU time, measured a few frames late
    double renderMs() const { return lastRenderMs_; }  // scene rendering's GPU time
    double targetMs() const { return targetMs_; }
    bool calibrated() const { return calState_ == 2; }
    double totalMs() const { return totalMs_; }  // GPU time per frame (smoothed), rendering + extra work

private:
    template <class T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;
    void collect();
    void beginFrame();
    void runLoad();
    void endFrame(ID3D11Texture2D* source);
    bool createRenderTarget(std::string* error);
    ComPtr<ID3D11Device> dev_;
    ComPtr<ID3D11DeviceContext> ctx_;
    ComPtr<IDXGISwapChain1> swap_;
    ComPtr<ID3D11Texture2D> upload_;
    ComPtr<ID3D11Texture2D> render_;
    ComPtr<ID3D11UnorderedAccessView> renderUav_;
    ComPtr<ID3D11Texture2D> ui_;
    ComPtr<ID3D11ShaderResourceView> uiSrv_;
    bool uiUsed_ = false;
    gfg::Game3DGpu game_;
    bool haveGame_ = false;
    ComPtr<ID3D11ComputeShader> cs_;
    ComPtr<ID3D11Texture2D> scratch_;
    ComPtr<ID3D11UnorderedAccessView> scratchUav_;
    ComPtr<ID3D11Buffer> cb_;
    struct Timing {
        ComPtr<ID3D11Query> disjoint, begin, mid, end;
        bool pending = false;
        int state = 0;  // calibration state when issued
    };
    Timing timing_[4];
    Timing* current_ = nullptr;
    int timingIndex_ = 0;
    int width_ = 0, height_ = 0;
    double targetMs_ = 0.0, lastLoadMs_ = 0.0, lastRenderMs_ = 0.0;
    double iterations_ = 64.0;
    int calState_ = 0;  // 0 measure rendering, 1 calibrate the extra work, 2 fixed
    std::vector<double> renderSamples_;
    double calStart_ = 0.0, totalMs_ = 0.0;
    bool vsync_ = false;
};

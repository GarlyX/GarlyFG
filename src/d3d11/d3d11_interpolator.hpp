#pragma once
// D3D11 compute backend. Requires feature level 11_0 (cs_5_0) which every
// NVIDIA (Fermi+), AMD (HD 5000+) and Intel (HD 4000+) GPU supports.

#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <initializer_list>
#include <vector>

#include "garlyfg/interpolator.hpp"

namespace gfg {

class D3D11Interpolator final : public IFrameInterpolator {
public:
    D3D11Interpolator();
    ~D3D11Interpolator() override;

    BackendType type() const override { return BackendType::D3D11; }
    std::string name() const override { return "D3D11 Compute"; }
    std::string deviceName() const override { return adapterName_; }

    bool initialize(int width, int height, const FGSettings& s, std::string* error) override;
    void reset() override;
    bool pushFrame(const ImageRGBA8& frame) override;
    bool interpolate(float t, ImageRGBA8* out) override;
    bool readFlow(FlowDebug& out) override;
    const InterpStats& stats() const override { return stats_; }

    // Zero-copy integration (capture -> generate -> present on the same device).
    // Call setColorFormat(DXGI_FORMAT_B8G8R8A8_UNORM) before initialize() for capture input.
    // DXGI_FORMAT_R16G16B16A16_FLOAT = HDR (scRGB, linear): luma becomes PQ, the output texture RGBA16F.
    void setColorFormat(DXGI_FORMAT f) { colorFormat_ = f; }

    // Shared device (live mode): one D3D11 device per adapter for the whole process, created once and reused by
    // every game mode session. Creating a device while a game fills the GPU waited 4-9 s and more inside NVIDIA's
    // capture hook (nvspcap64.dll in D3D11CreateDevice; the "başlatılıyor" hang with Red Dead Redemption 2), so the
    // app creates it at launch (prewarmSharedDevice) and a session started later does not create one.
    // Only for one user at a time (the immediate context is not thread safe): a session that was abandoned while
    // stuck calls dropSharedDevices() so the next one does not share a context with the stuck thread.
    void setSharedDevice(bool on) { sharedDevice_ = on; }

    // Motion summary (live mode): the forward flow of each pair is copied to a staging ring and read back a frame or
    // two later without waiting for the GPU. motionSummary() gives the newest one that is ready: the 90th percentile
    // of the motion vector length in full-resolution pixels per real frame interval.
    void setMotionSummary(bool on) { motionSummary_ = on; }
    bool motionSummary(float& p90Px);
    static bool prewarmSharedDevice(int adapterIndex, std::string* error = nullptr);
    static void dropSharedDevices();
    bool hdr() const { return colorFormat_ == DXGI_FORMAT_R16G16B16A16_FLOAT; }
    bool pushTexture(ID3D11Texture2D* src);  // GPU frame in colorFormat, at least width x height
    ID3D11Device* device() const { return device_.Get(); }
    ID3D11DeviceContext* context() const { return ctx_.Get(); }
    ID3D11Texture2D* outputTexture() const { return final_->tex.Get(); }
    ID3D11ShaderResourceView* outputSRV() const { return final_->srv.Get(); }   // last interpolate()
    ID3D11ShaderResourceView* newestFrameSRV() const { return color_[newest_].srv.Get(); }
    bool hasPair() const { return count_ >= 2; }
    // false = asynchronous (no GPU waits, stats only refreshed when sampled with true).
    void setGpuTiming(bool on) { settings_.gpuTiming = on; }
    // Low-confidence fallback strength (FGSettings::fallbackStrength), read per interpolate(): no rebuild needed.
    void setFallbackStrength(float s) { settings_.fallbackStrength = s; }
    // Asynchronous GPU timing with timestamp queries: motionMs / interpMs are the GPU execution time of a
    // recent pair, read a few frames later without ever waiting (live mode). Ignored while gpuTiming is on.
    void setTimestampTiming(bool on);

private:
    template <class T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;

    struct Tex {
        ComPtr<ID3D11Texture2D> tex;
        ComPtr<ID3D11ShaderResourceView> srv;
        ComPtr<ID3D11UnorderedAccessView> uav;
        int w = 0, h = 0;
    };
    struct alignas(16) Constants {
        int32_t sizes[4];
        int32_t grid[4];
        int32_t motion[4];
        float motionF[4];
        float interp[4];
        float scene[4];
        float motion2[4];  // x: rescue threshold, y: rescue radius
        float hud[4];      // x: static tau (0 = off), y: min neighbours, z: ratio, w: rect count
        float hudRects[16];
    };

    bool createDevice(std::string* error);
    bool sharedDevice_ = false;
    bool compileShaders(std::string* error, bool neural = false);
    bool createResources(std::string* error);
    bool createTexture(int w, int h, DXGI_FORMAT fmt, bool uav, Tex& out, std::string* error);
    void setConstants(const Constants& c);
    void fillHud(Constants& c) const;
    void dispatch(ID3D11ComputeShader* cs, std::initializer_list<ID3D11ShaderResourceView*> srvs,
                  std::initializer_list<ID3D11UnorderedAccessView*> uavs, int groupsX, int groupsY);
    void buildPyramid(int slot);
    void estimateFlow(int srcSlot, int dstSlot, Tex& medianOut, Tex& medianHalf, ID3D11ShaderResourceView* temporal);
    void waitIdle();
    bool afterUpload();
    void resolveStats(bool wait = true);

    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> ctx_;
    std::string adapterName_;

    ComPtr<ID3D11ComputeShader> csLuma_, csDown_, csSearch_, csPropagate_, csMedian_, csConsistency_, csInterp_,
        csCandidate_, csSample_, csStatic_, csNnHidden_, csNnOutput_, csFence_;
    ComPtr<ID3D11Buffer> fenceBuf_;
    ComPtr<ID3D11UnorderedAccessView> fenceUav_;
    void timingFence(ID3D11ShaderResourceView* lastOutput);  // see kFence
    ComPtr<ID3D11Buffer> cb_;
    ComPtr<ID3D11SamplerState> linear_;

    Tex color_[2];
    std::vector<Tex> luma_[2];
    std::vector<Tex> flowLevels_;
    Tex medF_, medB_, out_;
    Tex candidate_;  // RGBA32F selected motion vector + static flag; allocated only for stage profiling
    Tex search_;  // pass-1 search result, sized for the finest grid
    Tex prevF_, prevB_;  // previous pair's median flow (temporal predictor)
    // Phase 16: neural refinement (weights buffer, 16-channel hidden layer, refined output)
    ComPtr<ID3D11Buffer> nnW_;  // weights constant buffer (b1)
    Tex nnH_[4], refined_;
    const Tex* final_ = &out_;  // texture holding the last generated frame
    bool createNeural(std::string* error);
    void dispatchNeuralOutput();
    Tex conf_;    // Phase 8: per block confidence (R8_UNORM, flow grid)
    Tex static_;  // Phase 7: static overlay mask (R8_UNORM, full resolution)
    Tex medF16_, medB16_;  // R16G16_FLOAT copies of the median flow, read by the interpolation pass
    bool hasTemporal_ = false;
    ComPtr<ID3D11Texture2D> outStaging_, flowStaging_;
    bool motionSummary_ = false;
    ComPtr<ID3D11Texture2D> motionStaging_[3];
    bool motionPending_[3] = {false, false, false};
    uint64_t motionSerial_[3] = {0, 0, 0};
    uint64_t motionNext_ = 0;
    int motionW_ = 0, motionH_ = 0;
    std::vector<float> motionScratch_;
    ComPtr<ID3D11Buffer> statsBuf_, statsStaging_;
    ComPtr<ID3D11UnorderedAccessView> statsUav_;
    // Raw float2 per pixel: selected vectors, ping-pong (one is read as the previous frame's, the other written).
    ComPtr<ID3D11Buffer> selBuf_[2];
    ComPtr<ID3D11UnorderedAccessView> selUav_[2];
    ComPtr<ID3D11ShaderResourceView> selSrv_[2];
    int selWrite_ = 0;
    ComPtr<ID3D11Query> event_;
    bool statsPending_ = false;

    // Timestamp timing: one disjoint bracket per real frame (motion + its generated frames), ring of 4.
    static constexpr int kTsFrames = 4, kTsInterp = 8;
    struct TsFrame {
        ComPtr<ID3D11Query> disjoint, motion0, motion1, interp0[kTsInterp], interp1[kTsInterp];
        int interps = 0;
        bool open = false;     // between Begin and End of the disjoint query
        bool pending = false;  // ended, results not read yet
    };
    TsFrame ts_[kTsFrames];
    int tsCur_ = -1;  // open bracket, -1 = none
    bool tsOn_ = false;
    bool createTimestamps();
    void tsCollect();
    void tsBeginFrame();

    DXGI_FORMAT colorFormat_ = DXGI_FORMAT_R8G8B8A8_UNORM;
    int newest_ = 1;
    int count_ = 0;
    InterpStats stats_{};
};

}  // namespace gfg

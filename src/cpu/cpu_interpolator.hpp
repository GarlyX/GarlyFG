#pragma once
// Portable multi-threaded reference implementation of the GarlyFG algorithm.
// The D3D11 backend implements the very same algorithm in compute shaders
// (src/d3d11/d3d11_shaders.cpp). See README.md "Algoritma" for the description.

#include <memory>
#include <vector>

#include "garlyfg/interpolator.hpp"
#include "garlyfg/thread_pool.hpp"

namespace gfg {

struct FlowVec {
    float x = 0, y = 0;  // displacement in pixels of the level it lives on
    float cost = 0;      // best block SAD (mean |dLuma|)
    float flag = 0;      // 1 = forward/backward inconsistent
};

struct FlowField {
    int gw = 0, gh = 0;
    std::vector<FlowVec> v;
    void resize(int w, int h) { gw = w; gh = h; v.assign(static_cast<size_t>(w) * h, FlowVec{}); }
    FlowVec& at(int x, int y) { return v[static_cast<size_t>(y) * gw + x]; }
    const FlowVec& at(int x, int y) const { return v[static_cast<size_t>(y) * gw + x]; }
    const FlowVec& clampedAt(int x, int y) const {
        x = std::clamp(x, 0, gw - 1);
        y = std::clamp(y, 0, gh - 1);
        return v[static_cast<size_t>(y) * gw + x];
    }
};

class CpuInterpolator final : public IFrameInterpolator {
public:
    CpuInterpolator();
    ~CpuInterpolator() override;

    BackendType type() const override { return BackendType::CPU; }
    std::string name() const override;
    std::string deviceName() const override;

    bool initialize(int width, int height, const FGSettings& s, std::string* error) override;
    void reset() override;
    bool pushFrame(const ImageRGBA8& frame) override;
    bool interpolate(float t, ImageRGBA8* out) override;
    bool readFlow(FlowDebug& out) override;
    const InterpStats& stats() const override { return stats_; }

private:
    struct Pyramid {
        std::vector<ImageF32> levels;
    };

    void buildPyramid(const ImageRGBA8& src, Pyramid& p);
    void estimateFlow(const Pyramid& src, const Pyramid& dst, std::vector<FlowField>& levels, FlowField& out,
                      const FlowField* temporal);
    void medianFilter(const FlowField& in, FlowField& out);
    void consistency();
    void staticMask();
    void temporalSmooth();

    std::unique_ptr<ThreadPool> pool_;
    ImageRGBA8 frames_[2];
    Pyramid pyramids_[2];
    int newest_ = 1;  // slot of the most recently pushed frame
    int count_ = 0;

    std::vector<FlowField> fwdLevels_, bwdLevels_;
    FlowField fwd_, bwd_;  // median filtered, finest level
    FlowField tmp_;        // search result before propagation
    FlowField prevFwd_, prevBwd_;  // previous pair's flow (temporal predictor)
    std::vector<float> conf_;     // Phase 8: per block confidence (8-bit quantized like the GPU texture)
    ImageF32 static_;              // Phase 7: 1 = static overlay pixel (kept in place)
    std::vector<float> prevSel_;   // vector selected per pixel by this interpolate() (x, y), written
    std::vector<float> selRead_;   // ... and by the previous one, read (hysteresis, neighbour candidates)
    void forgetSelection();
    FlowField fwdH_, bwdH_;        // float16-rounded copies used by interpolate() (GPU parity)
    bool hasTemporal_ = false;
    ImageRGBA8 scratch_;
    ImageRGBA8 refineTmp_;  // Phase 16
    InterpStats stats_{};
    bool sceneCut_ = false;
};

}  // namespace gfg

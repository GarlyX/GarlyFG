#pragma once
// Backend interface: motion estimation + motion-compensated frame interpolation.
//
// Usage:
//   auto fg = createInterpolator(settings, &err);
//   fg->initialize(w, h, settings, &err);
//   fg->pushFrame(frame0);              // first frame, nothing to interpolate yet
//   fg->pushFrame(frame1);              // computes motion frame0 <-> frame1
//   fg->interpolate(0.5f, &out);        // frame at t = 0.5 between them
//   fg->pushFrame(frame2);              // frame1 becomes "prev", motion recomputed

#include <memory>
#include <string>
#include <vector>

#include "garlyfg/image.hpp"
#include "garlyfg/settings.hpp"

namespace gfg {

struct InterpStats {
    double motionMs = 0.0;       // last motion estimation incl. pyramid (GPU: synchronized wall time)
    double interpMs = 0.0;       // last interpolate() without readback (GPU: synchronized wall time)
    double readbackMs = 0.0;     // GPU -> CPU copy of the last interpolated frame
    double uploadMs = 0.0;       // CPU -> GPU upload (GPU) / frame copy (CPU) of the last pushed frame
    bool gpuTimes = false;       // true if motionMs/interpMs were measured with GPU synchronization
    bool sceneChange = false;    // last frame pair was classified as a scene cut
    float meanCost = 0.0f;       // mean block matching error (luma, 0..1)
    float inconsistentFraction = 0.0f;
    // Per-stage times of the last pushFrame / interpolate (D3D11, only with FGSettings::profileStages).
    double stagePyramidMs = 0, stageFlowFwdMs = 0, stageFlowBwdMs = 0, stageConsistencyMs = 0;
    double stageCandidateMs = 0, stageSampleMs = 0, stageStaticMaskMs = 0, stageNeuralMs = 0;
    // interpolate(): constant upload and the GPU sync before the first pass (part of the total, measured separately).
    double stageInterpSetupMs = 0;
    // pushFrame / pushTexture: stats clear and the wait for the pending upload copy before the pyramid.
    double stageMotionSetupMs = 0;
    // Rescue searches / blocks eligible for rescue, accumulated over both flow directions and pyramid levels.
    // Zero when profiling is disabled or no block is eligible. CPU does not report GPU sub-stage times.
    float rescueFraction = 0.0f;
};

// Debug view of the forward flow field (prev -> next) in full-resolution pixels.
struct FlowDebug {
    int gridWidth = 0;
    int gridHeight = 0;
    float cellSize = 0.0f;          // full-res pixels per grid cell
    std::vector<float> xy;          // gridWidth * gridHeight * 2
};

class IFrameInterpolator {
public:
    virtual ~IFrameInterpolator() = default;

    virtual BackendType type() const = 0;
    virtual std::string name() const = 0;        // e.g. "CPU (16 thread)" / "D3D11 Compute"
    virtual std::string deviceName() const = 0;  // GPU / CPU description

    virtual bool initialize(int width, int height, const FGSettings& s, std::string* error) = 0;
    virtual void reset() = 0;  // forget pushed frames

    // Push the next real frame. Returns true once two frames are available and motion
    // between them has been estimated (interpolate() is then valid).
    virtual bool pushFrame(const ImageRGBA8& frame) = 0;

    // Generate the frame at time t in (0,1) between the last two pushed frames.
    // out == nullptr keeps the result on the device (benchmarks / GPU presentation).
    // t in (0, 1): between the two newest frames; t in (1, 2]: extrapolated after the newest frame (Phase 14).
    virtual bool interpolate(float t, ImageRGBA8* out) = 0;

    virtual bool readFlow(FlowDebug& out) = 0;
    virtual const InterpStats& stats() const = 0;

    int width() const { return width_; }
    int height() const { return height_; }
    const MotionParams& motionParams() const { return params_; }
    const FGSettings& settings() const { return settings_; }

    bool setFrames(const ImageRGBA8& prev, const ImageRGBA8& next) {
        reset();
        pushFrame(prev);
        return pushFrame(next);
    }

protected:
    int width_ = 0;
    int height_ = 0;
    MotionParams params_{};
    FGSettings settings_{};
};

// Backend creation. Returns nullptr (and fills error) if the backend is unavailable.
std::unique_ptr<IFrameInterpolator> createInterpolator(const FGSettings& s, std::string* error);
// Creates and initializes in one go.
std::unique_ptr<IFrameInterpolator> createAndInitialize(const FGSettings& s, int width, int height,
                                                        std::string* error);
std::vector<BackendType> compiledBackends();

}  // namespace gfg

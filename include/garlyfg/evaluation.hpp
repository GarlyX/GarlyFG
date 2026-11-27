#pragma once
// Shared quality + performance evaluation used by tools/ and the TUI.

#include <string>

#include "garlyfg/interpolator.hpp"
#include "garlyfg/synthetic_scene.hpp"

namespace gfg {

class ThreadPool;

struct QualityResult {
    SceneType scene = SceneType::Objects;
    int multiplier = 2;
    int samples = 0;
    double psnrFG = 0, ssimFG = 0;        // GarlyFG output vs ground truth
    double psnrBlend = 0, ssimBlend = 0;  // naive cross-fade baseline
    double psnrDup = 0, ssimDup = 0;      // frame duplication baseline (nearest real frame)
    int sceneCutsDetected = 0;
    int pairs = 0;
};

// Renders `pairs` consecutive real-frame pairs of the scene, generates the
// multiplier-1 in-between frames and compares them against the analytic ground truth.
QualityResult evaluateQuality(IFrameInterpolator& fg, SceneType scene, int multiplier, int pairs,
                              ThreadPool* pool, uint32_t seed = 7, bool verbose = false);

struct BenchResult {
    int width = 0, height = 0, multiplier = 2;
    double uploadMs = 0;       // per real frame (CPU -> GPU copy; 0 when frames are already on the GPU)
    double motionMs = 0;       // per real frame
    double interpMs = 0;       // per generated frame
    double perRealFrameMs = 0; // motion + (multiplier-1) * interp
    double wallPerRealMs = 0;  // wall clock incl. submission / sync overhead
    double maxBaseFps = 0;     // base fps sustainable for this cost
    double maxOutputFps = 0;
    bool gpuTimes = false;
};

// Measures the steady-state cost (no readback) of frame generation.
BenchResult benchmark(IFrameInterpolator& fg, int multiplier, int iterations, ThreadPool* pool);

}  // namespace gfg

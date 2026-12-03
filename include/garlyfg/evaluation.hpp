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
    double edgeFG = 0, edgeBlend = 0;     // gradient weighted PSNR (halo / edge errors)
    double flickerFG = 0, flickerBlend = 0;  // temporal flicker of the error (lower is better)
    double hudFG = 0, hudBlend = 0;          // PSNR inside the static overlays (HUD box + subtitle text)
    int sceneCutsDetected = 0;
    int pairs = 0;
};

// Renders `pairs` consecutive real-frame pairs of the scene, generates the
// multiplier-1 in-between frames and compares them against the analytic ground truth.
// extrapolate (Phase 14): generate frames after the newest one (t = 1 + k/multiplier) and compare with the
// future ground truth; "Kopya" is then holding the newest frame.
// timeStep: scene time between two real frames. Scenes move at their 60 FPS speed per unit, so 2.0 shows the
// same motion sampled at 30 FPS (twice the displacement per real frame), 3.0 at 20 FPS.
QualityResult evaluateQuality(IFrameInterpolator& fg, SceneType scene, int multiplier, int pairs,
                              ThreadPool* pool, uint32_t seed = 7, bool verbose = false, bool extrapolate = false,
                              double timeStep = 1.0);

// --- recorded corpus ------------------------------------------------------------------------
// A corpus is a directory with frame_00000.bmp ... and times.txt (one timestamp in seconds per
// line), recorded at `stride` times the frame rate the generator will see. Every stride-th frame
// is fed as a "real" frame; the frames in between are the ground truth for t = k / stride.
struct Corpus {
    std::vector<ImageRGBA8> frames;
    std::vector<double> times;
};
bool loadCorpus(const std::string& dir, Corpus& out, std::string* error, int maxFrames = 0);
bool saveCorpus(const std::string& dir, const Corpus& c, std::string* error);

struct CorpusResult {
    int samples = 0;
    int skipped = 0;  // groups rejected because the recording timing was not evenly spaced
    double psnrFG = 0, ssimFG = 0, edgeFG = 0, flickerFG = 0;
    double psnrBlend = 0, psnrDup = 0, edgeBlend = 0, flickerBlend = 0;
    double borderFG = 0, borderBlend = 0;  // outer 32 px (content entering the screen)
    double blockShareFG = 0;               // share of the error in the worst 5 % of 16x16 tiles (blockiness)
    int worseThanCopy = 0;                 // generated frames below the nearest real frame (PSNR)
};
// extrapolate: frames after B are predicted from A -> B (t = 1 + k / stride) and compared with the recorded frames
// that follow B; "blend" and "dup" are then the newest real frame repeated. dumpDir: writes the predictions
// (extrapolation only) as BMP next to the ground truth for a visual check.
CorpusResult evaluateCorpus(IFrameInterpolator& fg, const Corpus& corpus, int stride, bool extrapolate = false,
                            const std::string& dumpDir = {}, bool verbose = false);

// A recorded SDR corpus as an SDR game looks through HDR capture (scRGB, white = sdrWhiteNits) through the FP16 path
// of the D3D11 backend; PSNR in PQ code values. "dup" = the nearest (interpolation) or newest (extrapolation) real
// frame. Windows / D3D11 only; false if the backend is not available.
bool evaluateHdrCorpus(const Corpus& corpus, int stride, bool extrapolate, float sdrWhiteNits, const FGSettings& base,
                       CorpusResult& r, std::string* error);

// HDR (Phase 13, Windows / D3D11 only): the scene expanded to scRGB (highlights up to 640 nits) through the FP16
// path; PSNR in PQ code values (0..1). Returns false if the D3D11 backend is not available.
struct HdrQualityResult {
    SceneType scene = SceneType::Objects;
    double psnrFG = 0, psnrBlend = 0;
    double peakNits = 0;  // brightest generated pixel
    int samples = 0, pairs = 0, sceneCuts = 0;
};
bool evaluateHdrQuality(SceneType scene, int width, int height, int multiplier, int pairs, const FGSettings& settings,
                        HdrQualityResult& out, std::string* error);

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
    // Averaged profile counters from the same iterations (not a different, final frame).
    InterpStats stages;
};

// Measures the steady-state cost (no readback) of frame generation.
// scene: content to time (Objects by default; SceneCut = worst case for the motion search).
BenchResult benchmark(IFrameInterpolator& fg, int multiplier, int iterations, ThreadPool* pool,
                      SceneType scene = SceneType::Objects);

}  // namespace gfg

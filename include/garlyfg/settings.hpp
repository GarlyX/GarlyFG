#pragma once
// Frame generation settings shared by all backends.

#include <string>

namespace gfg {

enum class BackendType {
    Auto,   // D3D11 if a DX11 GPU is available, otherwise CPU
    CPU,    // portable multi-threaded reference implementation
    D3D11,  // compute-shader backend, vendor agnostic (NVIDIA / AMD / Intel / any FL11 GPU)
};

enum class QualityPreset {
    Performance,  // motion on 1/4 resolution, minimal refinement
    Balanced,     // motion on 1/2 resolution
    Quality,      // motion on full resolution, wider refinement
};

const char* toString(BackendType b);
const char* toString(QualityPreset q);
bool parseBackend(const std::string& s, BackendType& out);
bool parseQuality(const std::string& s, QualityPreset& out);

// Special adapter indices for the D3D11 backend.
inline constexpr int kAdapterAuto = -1;  // pick the most capable hardware adapter
inline constexpr int kAdapterWarp = -2;  // Microsoft WARP software rasterizer (testing)

inline constexpr int kMinMultiplier = 2;
inline constexpr int kMaxMultiplier = 4;

struct FGSettings {
    int multiplier = 2;  // 2x .. 4x  (1 real + N-1 generated frames per real frame)
    QualityPreset quality = QualityPreset::Balanced;
    // Flow scale (resolution of the motion field), independent of the preset's algorithm effort:
    // -1 = preset default (and automatic adaptation in live mode), 0 = 100 %, 1 = 50 %, 2 = 25 %, 3 = 12.5 %.
    int flowLevel = -1;
    BackendType backend = BackendType::Auto;
    int adapterIndex = kAdapterAuto;
    unsigned cpuThreads = 0;  // 0 = all hardware threads

    // Scene-cut detection: when motion search fails globally, generated frames
    // fall back to the nearest real frame instead of producing ghosted blends.
    // Calibrated with fg_quality --verbose: normal motion stays below cost 0.025 and
    // 5% inconsistent blocks, real cuts land around cost 0.08 and > 90% inconsistent.
    bool sceneChangeDetection = true;
    // Fast camera turns reach cost 0.04-0.06 with 50-79 % inconsistent blocks and count as cuts here: the nearest real
    // frame is shown. Interpolating them measured +0.4 dB (0.07 / 0.85) but tore walls and crates into blocks on
    // screen (125-degree flick, test game); a clean, slightly juddering frame is preferred (user's rule: clean image).
    float sceneCostThreshold = 0.04f;          // mean |dLuma| per pixel after best match
    float sceneFractionThreshold = 0.35f;      // fraction of forward/backward-inconsistent blocks
    float sceneHardCostThreshold = 0.15f;      // cut regardless of consistency above this
    float sceneHardFractionThreshold = 0.70f;  // cut regardless of cost above this

    // Occlusion softness (full resolution pixels) for forward/backward consistency weights.
    float occlusionTau = 2.0f;

    // Phase 7: static overlay (HUD / subtitle) protection. A pixel that is unchanged between the two real
    // frames while the scene around it moves, and that "no motion" explains clearly better than the local
    // motion vector, is kept in place; moving samples are not taken from such pixels.
    bool hudProtection = true;

    // Phase 8: low-confidence fallback. Per block confidence = match cost (full below fallbackCost0, zero above
    // fallbackCost1) x 0.5 if forward/backward inconsistent. Generated pixels move towards the nearest real
    // frame by (1 - confidence) * fallbackStrength: judder instead of ghosting where motion is unreliable.
    // 0 = off (default: lowers PSNR on every synthetic scene), 0.5 = normal, 1 = high.
    float fallbackStrength = 0.0f;
    // Phase 16 (experimental): tiny residual CNN applied to every generated frame (SDR only, not with
    // lightInterp). Trained on synthetic scenes; off by default.
    bool neuralRefine = false;
    // Cheapest interpolation path (5 candidates, bilinear fetches, coarse-level shortcut). Set by the power
    // saver; the Performance preset no longer implies it (it lost to plain blending on rotation at 20-30 FPS).
    bool lightInterp = false;
    float fallbackCost0 = 0.03f;
    float fallbackCost1 = 0.08f;
    float hudStaticTau = 0.01f;  // max |luma difference| of an unchanged pixel
    int hudMinNeighbours = 6;    // unchanged pixels required in the 3x3 neighbourhood
    float hudRatio = 0.5f;       // zero-motion error < ratio * local-motion error
    // User defined static regions (normalized 0..1, x1/y1 exclusive), e.g. a minimap; always kept in place.
    struct HudRect {
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    };
    static constexpr int kMaxHudRects = 4;
    HudRect hudRects[kMaxHudRects];
    int hudRectCount = 0;

    // D3D11: wait for the GPU after each stage and measure it (accurate stats, adds sync points).
    // Disable for maximum throughput when frames are presented directly on the GPU.
    bool gpuTiming = true;

    // Profiling: synchronize after every stage and fill InterpStats::stage* (fg_bench --stages).
    bool profileStages = false;
};

// Resolved motion-estimation parameters for a given resolution.
struct MotionParams {
    int blockSize = 8;     // block edge in pixels of the level being searched
    int levels = 1;        // number of pyramid levels (level 0 = full resolution)
    int finestLevel = 1;   // last level searched (flow lives on this level's block grid)
    int coarseRadius = 4;  // exhaustive search radius at the coarsest level
    int refineRadius = 1;  // local refinement radius on finer levels
    float lambda = 0.004f; // smoothness penalty per pixel of deviation from the parent vector
    // Phase 4: penalty per pixel of deviation from the 3x3 median of the level's search results
    // (propagation pass). Resolves periodic textures / aperture ambiguity (rotate +5.5 dB).
    float neighborLambda = 0.01f;
    // Phase 6: fast-motion rescue. A block whose best match is still poor after the candidate + local search
    // (mean abs luma difference > rescueThreshold) is searched exhaustively within +-rescueRadius around it
    // (all levels except the finest one).
    // Small fast objects vanish on the coarse levels, so their motion must be found again on finer ones.
    // Phase 9: temporal flow smoothing. A median vector within temporalRadius (flow-level px) of the previous
    // pair's vector moves towards it by temporalBlend * (1 - distance / temporalRadius): damps sub-pixel
    // jitter between pairs, real motion changes (larger than the radius) pass unchanged.
    float temporalBlend = 0.8f;
    float temporalRadius = 1.0f;
    float rescueThreshold = 0.04f;
    int rescueRadius = 8;  // 0 = off (Performance preset)
    // Per level the radius grows to cover at least rescueCoverage full-resolution pixels (capped at 24 blocks):
    // a fast small object can move further than +-8 level pixels on the half resolution level.
    int rescueCoverage = 64;
    bool light = false;    // Performance preset: no propagation above the finest level, 5 interp candidates

    int coarsestLevel() const { return levels - 1; }
    float flowScale() const { return static_cast<float>(1 << finestLevel); }       // level px -> full px
    float cellSize() const { return static_cast<float>(blockSize << finestLevel); }  // full px per grid cell
};

MotionParams resolveMotionParams(const FGSettings& s, int width, int height);
int presetFlowLevel(QualityPreset q);  // default flow level of a preset
const char* flowLevelName(int level);  // "%100" ... "%12.5"

inline bool isSceneCut(const FGSettings& s, float meanCost, float inconsistentFraction) {
    if (!s.sceneChangeDetection) return false;
    if (meanCost > s.sceneHardCostThreshold) return true;
    if (inconsistentFraction > s.sceneHardFractionThreshold) return true;
    return meanCost > s.sceneCostThreshold && inconsistentFraction > s.sceneFractionThreshold;
}

}  // namespace gfg

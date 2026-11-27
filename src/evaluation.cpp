#include "garlyfg/evaluation.hpp"

#include <algorithm>
#include <cstdio>

#include "garlyfg/metrics.hpp"
#include "garlyfg/timer.hpp"

namespace gfg {

QualityResult evaluateQuality(IFrameInterpolator& fg, SceneType sceneType, int multiplier, int pairs,
                              ThreadPool* pool, uint32_t seed, bool verbose) {
    QualityResult r;
    r.scene = sceneType;
    r.multiplier = multiplier;
    r.pairs = pairs;
    SyntheticScene scene(sceneType, fg.width(), fg.height(), seed);
    ImageRGBA8 A, B, gt, out, blend;
    fg.reset();
    scene.render(0.0, A, pool);
    fg.pushFrame(A);
    for (int i = 0; i < pairs; ++i) {
        scene.render(i + 1.0, B, pool);
        fg.pushFrame(B);
        bool printed = false;
        for (int k = 1; k < multiplier; ++k) {
            const float t = static_cast<float>(k) / static_cast<float>(multiplier);
            scene.render(i + static_cast<double>(t), gt, pool);
            fg.interpolate(t, &out);
            blendImages(A, B, t, blend);
            const ImageRGBA8& dup = t < 0.5f ? A : B;
            if (!printed) {
                // GPU backends resolve scene statistics during the first interpolate().
                printed = true;
                if (fg.stats().sceneChange) ++r.sceneCutsDetected;
                if (verbose)
                    std::printf("    [%s %dx] çift %d: maliyet %.4f tutarsız %.3f kesme %d\n", toString(sceneType),
                                multiplier, i, fg.stats().meanCost, fg.stats().inconsistentFraction,
                                fg.stats().sceneChange ? 1 : 0);
            }
            r.psnrFG += psnr(out, gt);
            r.ssimFG += ssim(out, gt);
            r.psnrBlend += psnr(blend, gt);
            r.ssimBlend += ssim(blend, gt);
            r.psnrDup += psnr(dup, gt);
            r.ssimDup += ssim(dup, gt);
            ++r.samples;
        }
        std::swap(A, B);
    }
    if (r.samples > 0) {
        const double n = r.samples;
        r.psnrFG /= n; r.ssimFG /= n; r.psnrBlend /= n; r.ssimBlend /= n; r.psnrDup /= n; r.ssimDup /= n;
    }
    return r;
}

BenchResult benchmark(IFrameInterpolator& fg, int multiplier, int iterations, ThreadPool* pool) {
    BenchResult r;
    r.width = fg.width();
    r.height = fg.height();
    r.multiplier = multiplier;
    SyntheticScene scene(SceneType::Objects, fg.width(), fg.height(), 3);
    ImageRGBA8 frames[3];
    for (int i = 0; i < 3; ++i) scene.render(i, frames[i], pool);

    fg.reset();
    fg.pushFrame(frames[0]);
    fg.pushFrame(frames[1]);
    fg.interpolate(0.5f, nullptr);  // warm-up (shader caches, allocations)

    iterations = std::max(1, iterations);
    double motion = 0, interp = 0, wall = 0, upload = 0;
    int interpCount = 0;
    for (int i = 0; i < iterations; ++i) {
        Timer w;
        fg.pushFrame(frames[(i + 2) % 3]);
        for (int k = 1; k < multiplier; ++k) {
            fg.interpolate(static_cast<float>(k) / multiplier, nullptr);
            interp += fg.stats().interpMs;
            ++interpCount;
        }
        wall += w.ms();
        motion += fg.stats().motionMs;
        upload += fg.stats().uploadMs;
    }
    r.motionMs = motion / iterations;
    r.uploadMs = upload / iterations;
    r.interpMs = interpCount ? interp / interpCount : 0.0;
    r.perRealFrameMs = r.motionMs + (multiplier - 1) * r.interpMs;
    r.wallPerRealMs = wall / iterations;
    const double cost = std::max(r.perRealFrameMs, 1e-3);
    r.maxBaseFps = 1000.0 / cost;
    r.maxOutputFps = r.maxBaseFps * multiplier;
    r.gpuTimes = fg.stats().gpuTimes;
    return r;
}

}  // namespace gfg

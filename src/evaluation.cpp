#include "garlyfg/evaluation.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>

#include "garlyfg/image_io.hpp"
#include "garlyfg/metrics.hpp"
#include "garlyfg/timer.hpp"

namespace gfg {

namespace {
// PSNR over the union of rectangles (static overlays).
double regionPsnr(const ImageRGBA8& a, const ImageRGBA8& b, const std::vector<SyntheticScene::Rect>& rects) {
    double se = 0.0;
    long long n = 0;
    for (const auto& r : rects) {
        for (int y = std::max(0, r.y0); y < std::min(a.height, r.y1); ++y) {
            const uint8_t* pa = a.row(y);
            const uint8_t* pb = b.row(y);
            for (int x = std::max(0, r.x0); x < std::min(a.width, r.x1); ++x) {
                for (int c = 0; c < 3; ++c) {
                    const double d = static_cast<double>(pa[x * 4 + c]) - pb[x * 4 + c];
                    se += d * d;
                }
                n += 3;
            }
        }
    }
    if (n == 0) return 0.0;
    const double mse = se / static_cast<double>(n);
    return mse <= 1e-10 ? 99.0 : 10.0 * std::log10(255.0 * 255.0 / mse);
}
}  // namespace

QualityResult evaluateQuality(IFrameInterpolator& fg, SceneType sceneType, int multiplier, int pairs,
                              ThreadPool* pool, uint32_t seed, bool verbose, bool extrapolate, double timeStep) {
    QualityResult r;
    r.scene = sceneType;
    r.multiplier = multiplier;
    r.pairs = pairs;
    SyntheticScene scene(sceneType, fg.width(), fg.height(), seed);
    const std::vector<SyntheticScene::Rect> huds = scene.hudRects();
    ImageRGBA8 A, B, gt, out, blend;
    ImageRGBA8 prevOut, prevGt, prevBlend;  // previous generated frame (flicker metric)
    int flickerSamples = 0;
    fg.reset();
    scene.render(0.0, A, pool);
    fg.pushFrame(A);
    for (int i = 0; i < pairs; ++i) {
        scene.render((i + 1.0) * timeStep, B, pool);
        fg.pushFrame(B);
        bool printed = false;
        for (int k = 1; k < multiplier; ++k) {
            const float t = static_cast<float>(k) / static_cast<float>(multiplier) + (extrapolate ? 1.0f : 0.0f);
            scene.render((i + static_cast<double>(t)) * timeStep, gt, pool);
            fg.interpolate(t, &out);
            blendImages(A, B, std::min(t, 1.0f), blend);  // extrapolation: "blend" = newest frame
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
            r.edgeFG += edgePsnr(out, gt);
            r.edgeBlend += edgePsnr(blend, gt);
            r.hudFG += regionPsnr(out, gt, huds);
            r.hudBlend += regionPsnr(blend, gt, huds);
            if (!prevOut.empty()) {
                r.flickerFG += errorFlicker(prevOut, prevGt, out, gt);
                r.flickerBlend += errorFlicker(prevBlend, prevGt, blend, gt);
                ++flickerSamples;
            }
            prevOut = out;
            prevGt = gt;
            prevBlend = blend;
            ++r.samples;
        }
        std::swap(A, B);
    }
    if (r.samples > 0) {
        const double n = r.samples;
        r.psnrFG /= n; r.ssimFG /= n; r.psnrBlend /= n; r.ssimBlend /= n; r.psnrDup /= n; r.ssimDup /= n;
        r.edgeFG /= n; r.edgeBlend /= n;
        r.hudFG /= n; r.hudBlend /= n;
    }
    if (flickerSamples > 0) {
        r.flickerFG /= flickerSamples;
        r.flickerBlend /= flickerSamples;
    }
    return r;
}

// --- corpus -----------------------------------------------------------------------------------

bool loadCorpus(const std::string& dir, Corpus& out, std::string* error, int maxFrames) {
    out = Corpus{};
    std::ifstream tf(dir + "/times.txt");
    if (!tf) {
        if (error) *error = "times.txt bulunamadı: " + dir;
        return false;
    }
    double t = 0;
    while (tf >> t) out.times.push_back(t);
    const int n = maxFrames > 0 ? std::min<int>(maxFrames, static_cast<int>(out.times.size()))
                                : static_cast<int>(out.times.size());
    out.times.resize(static_cast<size_t>(n));
    out.frames.resize(static_cast<size_t>(n));
    char name[64];
    for (int i = 0; i < n; ++i) {
        std::snprintf(name, sizeof(name), "/frame_%05d.bmp", i);
        if (!loadBMP(dir + name, out.frames[static_cast<size_t>(i)], error)) return false;
    }
    return n > 0;
}

bool saveCorpus(const std::string& dir, const Corpus& c, std::string* error) {
    std::ofstream tf(dir + "/times.txt");
    if (!tf) {
        if (error) *error = "yazılamadı: " + dir + "/times.txt";
        return false;
    }
    char name[64];
    for (size_t i = 0; i < c.frames.size(); ++i) {
        std::snprintf(name, sizeof(name), "/frame_%05d.bmp", static_cast<int>(i));
        if (!saveBMP(dir + name, c.frames[i], error)) return false;
        char line[64];
        std::snprintf(line, sizeof(line), "%.7f\n", i < c.times.size() ? c.times[i] : 0.0);
        tf << line;
    }
    return true;
}

CorpusResult evaluateCorpus(IFrameInterpolator& fg, const Corpus& corpus, int stride, bool extrapolate,
                            const std::string& dumpDir, bool verbose) {
    CorpusResult r;
    stride = std::max(2, stride);
    const int n = static_cast<int>(corpus.frames.size());
    if (n < stride + 1) return r;
    ImageRGBA8 out, blend, prevOut, prevGt, prevBlend;
    int flickerSamples = 0;
    fg.reset();
    bool primed = false;
    const int ahead = extrapolate ? stride : 0;  // extrapolation also needs the frames after B
    for (int i = 0; i + stride + ahead < n; i += stride) {
        const ImageRGBA8& A = corpus.frames[static_cast<size_t>(i)];
        const ImageRGBA8& B = corpus.frames[static_cast<size_t>(i + stride)];
        if (A.width != fg.width() || A.height != fg.height()) {
            ++r.skipped;
            continue;
        }
        // Reject groups whose capture timing is uneven (a dropped or duplicated recording frame
        // would make the "ground truth" sit at the wrong t).
        bool even = corpus.times.size() == corpus.frames.size();
        if (even) {
            const double span = corpus.times[static_cast<size_t>(i + stride)] - corpus.times[static_cast<size_t>(i)];
            for (int k = 1; k < stride + ahead && even; ++k) {
                const double expect = span * k / stride;
                const double got = corpus.times[static_cast<size_t>(i + k)] - corpus.times[static_cast<size_t>(i)];
                even = span > 0 && std::fabs(got - expect) < 0.25 * span / stride;
            }
        }
        if (!primed) {
            fg.pushFrame(A);
            primed = true;
        }
        fg.pushFrame(B);
        if (!even) {
            ++r.skipped;
            prevOut = ImageRGBA8{};
            continue;
        }
        for (int k = 1; k < stride; ++k) {
            const float t = static_cast<float>(k) / static_cast<float>(stride) + (extrapolate ? 1.0f : 0.0f);
            const ImageRGBA8& gt = corpus.frames[static_cast<size_t>(i + k + ahead)];
            fg.interpolate(t, &out);
            if (extrapolate) blend = B;
            else blendImages(A, B, t, blend);
            if (!dumpDir.empty()) {
                char name[64];
                std::snprintf(name, sizeof(name), "/%05d_pred.bmp", i + k + ahead);
                saveBMP(dumpDir + name, out);
                std::snprintf(name, sizeof(name), "/%05d_gt.bmp", i + k + ahead);
                saveBMP(dumpDir + name, gt);
            }
            const double pf = psnr(out, gt), pd = psnr(t < 0.5f ? A : B, gt);
            if (verbose)
                std::printf("    kare %d: GarlyFG %.2f dB, kopya %.2f dB | maliyet %.4f tutarsız %.3f\n", i + k + ahead, pf,
                            pd, fg.stats().meanCost, fg.stats().inconsistentFraction);
            r.psnrFG += pf;
            r.ssimFG += ssim(out, gt);
            r.edgeFG += edgePsnr(out, gt);
            r.psnrBlend += psnr(blend, gt);
            r.edgeBlend += edgePsnr(blend, gt);
            r.borderFG += borderPsnr(out, gt);
            r.blockShareFG += worstBlockShare(out, gt);
            if (pf < pd) ++r.worseThanCopy;
            r.borderBlend += borderPsnr(blend, gt);
            r.psnrDup += pd;
            if (!prevOut.empty()) {
                r.flickerFG += errorFlicker(prevOut, prevGt, out, gt);
                r.flickerBlend += errorFlicker(prevBlend, prevGt, blend, gt);
                ++flickerSamples;
            }
            prevOut = out;
            prevGt = gt;
            prevBlend = blend;
            ++r.samples;
        }
    }
    if (r.samples > 0) {
        const double s = r.samples;
        r.psnrFG /= s; r.ssimFG /= s; r.edgeFG /= s; r.psnrBlend /= s; r.edgeBlend /= s; r.psnrDup /= s;
        r.borderFG /= s; r.borderBlend /= s; r.blockShareFG /= s;
    }
    if (flickerSamples > 0) {
        r.flickerFG /= flickerSamples;
        r.flickerBlend /= flickerSamples;
    }
    return r;
}

BenchResult benchmark(IFrameInterpolator& fg, int multiplier, int iterations, ThreadPool* pool, SceneType sceneType) {
    BenchResult r;
    r.width = fg.width();
    r.height = fg.height();
    r.multiplier = multiplier;
    SyntheticScene scene(sceneType, fg.width(), fg.height(), 3);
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
        r.stages.stagePyramidMs += fg.stats().stagePyramidMs;
        r.stages.stageFlowFwdMs += fg.stats().stageFlowFwdMs;
        r.stages.stageFlowBwdMs += fg.stats().stageFlowBwdMs;
        r.stages.stageConsistencyMs += fg.stats().stageConsistencyMs;
        r.stages.stageStaticMaskMs += fg.stats().stageStaticMaskMs;
        r.stages.stageMotionSetupMs += fg.stats().stageMotionSetupMs;
        r.stages.rescueFraction += fg.stats().rescueFraction;
        for (int k = 1; k < multiplier; ++k) {
            fg.interpolate(static_cast<float>(k) / multiplier, nullptr);
            interp += fg.stats().interpMs;
            r.stages.stageCandidateMs += fg.stats().stageCandidateMs;
            r.stages.stageSampleMs += fg.stats().stageSampleMs;
            r.stages.stageNeuralMs += fg.stats().stageNeuralMs;
            r.stages.stageInterpSetupMs += fg.stats().stageInterpSetupMs;
            ++interpCount;
        }
        wall += w.ms();
        motion += fg.stats().motionMs;
        upload += fg.stats().uploadMs;
    }
    r.motionMs = motion / iterations;
    r.uploadMs = upload / iterations;
    r.interpMs = interpCount ? interp / interpCount : 0.0;
    r.stages.stagePyramidMs /= iterations;
    r.stages.stageFlowFwdMs /= iterations;
    r.stages.stageFlowBwdMs /= iterations;
    r.stages.stageConsistencyMs /= iterations;
    r.stages.stageStaticMaskMs /= iterations;
    r.stages.stageMotionSetupMs /= iterations;
    r.stages.rescueFraction /= iterations;
    if (interpCount) {
        r.stages.stageCandidateMs /= interpCount;
        r.stages.stageSampleMs /= interpCount;
        r.stages.stageNeuralMs /= interpCount;
        r.stages.stageInterpSetupMs /= interpCount;
    }
    r.perRealFrameMs = r.motionMs + (multiplier - 1) * r.interpMs;
    r.wallPerRealMs = wall / iterations;
    const double cost = std::max(r.perRealFrameMs, 1e-3);
    r.maxBaseFps = 1000.0 / cost;
    r.maxOutputFps = r.maxBaseFps * multiplier;
    r.gpuTimes = fg.stats().gpuTimes;
    return r;
}

}  // namespace gfg

// fg_imgtool - offline image utilities for frame generation testing.
//
//   fg_imgtool interp A.bmp B.bmp [--multiplier 4] [--out prefix] [--backend cpu|d3d11] [--quality Q] [--flow flow.bmp]
//   fg_imgtool make <scene> <WxH> <outdir> [--multiplier 4]   write a synthetic pair + ground truth frames
//   fg_imgtool diff X.bmp Y.bmp                                 PSNR / SSIM / mean abs diff
//   fg_imgtool corpus <scene> <WxH> <dir> [--frames N] [--stride 2]  synthetic corpus (fg_quality --corpus)
//   fg_imgtool nndata <dir> [--res WxH] [--seeds 12] [--pairs 3] [--scenes all] [--times 0.5,0.33]  neural training data
//   fg_imgtool selftest                                         BMP round trip + interpolation sanity check

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#endif

#include "tool_common.hpp"

using namespace gfg;

namespace {

int usage() {
    std::printf("fg_imgtool interp A.bmp B.bmp [--multiplier 4] [--out önek] [--backend cpu|d3d11] [--quality Q] [--flow f.bmp]\n"
                "fg_imgtool make <sahne> <GENxYÜK> <klasör> [--multiplier 4]\n"
                "fg_imgtool diff X.bmp Y.bmp\n"
                "fg_imgtool corpus <sahne> <GENxYÜK> <klasör> [--frames 33] [--stride 2]   (sentetik korpus)\n"
                "fg_imgtool nndata <klasör> [--res GENxYÜK] [--seeds 12] [--pairs 3] [--scenes all] [--times 0.5,0.33]\n"
                "fg_imgtool selftest\n");
    return 2;
}

int cmdInterp(const tools::Args& args) {
    const auto& pos = args.positional();
    if (pos.size() < 3) return usage();
    ImageRGBA8 a, b;
    std::string err;
    if (!loadBMP(pos[1], a, &err) || !loadBMP(pos[2], b, &err)) {
        std::fprintf(stderr, "HATA: %s\n", err.c_str());
        return 1;
    }
    if (a.width != b.width || a.height != b.height) {
        std::fprintf(stderr, "HATA: görüntü boyutları farklı\n");
        return 1;
    }
    FGSettings s;
    s.backend = BackendType::Auto;
    if (args.has("backend")) parseBackend(args.get("backend"), s.backend);
    if (args.has("quality")) parseQuality(args.get("quality"), s.quality);
    s.adapterIndex = tools::parseAdapter(args);
    const int m = std::clamp(args.getInt("multiplier", 2), 2, 8);
    auto fg = createAndInitialize(s, a.width, a.height, &err);
    if (!fg) {
        std::fprintf(stderr, "HATA: %s\n", err.c_str());
        return 1;
    }
    fg->setFrames(a, b);
    const std::string prefix = args.get("out", "garlyfg_out");
    std::printf("%s | %s | hareket %.2f ms%s\n", fg->name().c_str(), fg->deviceName().c_str(), fg->stats().motionMs,
                fg->stats().sceneChange ? " | SAHNE KESMESİ algılandı" : "");
    for (int k = 1; k < m; ++k) {
        ImageRGBA8 out;
        fg->interpolate(static_cast<float>(k) / m, &out);
        const std::string path = prefix + "_" + std::to_string(k) + ".bmp";
        saveBMP(path, out);
        std::printf("  t=%.3f -> %s (%.2f ms)\n", static_cast<double>(k) / m, path.c_str(), fg->stats().interpMs);
    }
    if (args.has("flow")) {
        FlowDebug fd;
        if (fg->readFlow(fd)) {
            saveBMP(args.get("flow"), visualizeFlow(fd, a.width, a.height));
            std::printf("  hareket alanı -> %s\n", args.get("flow").c_str());
        }
    }
    return 0;
}

int cmdMake(const tools::Args& args) {
    const auto& pos = args.positional();
    if (pos.size() < 4) return usage();
    SceneType sc;
    int w = 0, h = 0;
    if (!parseScene(pos[1], sc) || std::sscanf(pos[2].c_str(), "%dx%d", &w, &h) != 2) return usage();
    const std::string dir = pos[3];
    const int m = std::clamp(args.getInt("multiplier", 4), 2, 8);
    ThreadPool pool;
    SyntheticScene scene(sc, w, h, 7);
    ImageRGBA8 img;
    scene.render(0, img, &pool);
    saveBMP(dir + "/frame_a.bmp", img);
    scene.render(1, img, &pool);
    saveBMP(dir + "/frame_b.bmp", img);
    for (int k = 1; k < m; ++k) {
        scene.render(static_cast<double>(k) / m, img, &pool);
        saveBMP(dir + "/gt_" + std::to_string(k) + ".bmp", img);
    }
    std::printf("%s sahnesi yazıldı: %s (frame_a, frame_b, gt_1..gt_%d)\n", toString(sc), dir.c_str(), m - 1);
    return 0;
}

int cmdDiff(const tools::Args& args) {
    const auto& pos = args.positional();
    if (pos.size() < 3) return usage();
    ImageRGBA8 a, b;
    std::string err;
    if (!loadBMP(pos[1], a, &err) || !loadBMP(pos[2], b, &err)) {
        std::fprintf(stderr, "HATA: %s\n", err.c_str());
        return 1;
    }
    std::printf("PSNR %.3f dB | SSIM %.5f | ort. mutlak fark %.3f\n", psnr(a, b), ssim(a, b), meanAbsDiff(a, b));
    return 0;
}

// Synthetic corpus in fg_record's format: frame j shows scene time j / stride, so every stride-th
// frame is a "real" frame and the frames in between are exact ground truth.
int cmdCorpus(const tools::Args& args) {
    const auto& pos = args.positional();
    if (pos.size() < 4) return usage();
    SceneType sc;
    int w = 0, h = 0;
    if (!parseScene(pos[1], sc) || std::sscanf(pos[2].c_str(), "%dx%d", &w, &h) != 2) return usage();
    const int frames = std::max(3, args.getInt("frames", 33));
    const int stride = std::max(2, args.getInt("stride", 2));
    ThreadPool pool;
    SyntheticScene scene(sc, w, h, 7);
    Corpus c;
    c.frames.resize(static_cast<size_t>(frames));
    for (int j = 0; j < frames; ++j) {
        scene.render(static_cast<double>(j) / stride, c.frames[static_cast<size_t>(j)], &pool);
        c.times.push_back(j / 60.0);
    }
    std::error_code ec;
    std::filesystem::create_directories(pos[3], ec);
    std::string err;
    if (!saveCorpus(pos[3], c, &err)) {
        std::fprintf(stderr, "HATA: %s\n", err.c_str());
        return 1;
    }
    std::printf("korpus yazıldı: %s (%d kare, adım %d)\n", pos[3].c_str(), frames, stride);
    return 0;
}

// Training data for the neural refinement (Phase 16): for every scene / seed / pair the two real frames, the
// interpolated frame at t = 0.5 and the ground truth, as BMPs (sample_<n>_{a,b,out,gt}.bmp). Seed 7 is what
// fg_quality evaluates, so it is never written here.
int cmdNnData(const tools::Args& args) {
    const auto& pos = args.positional();
    if (pos.size() < 2) return usage();
    int w = 640, h = 360;
    std::sscanf(args.get("res", "640x360").c_str(), "%dx%d", &w, &h);
    const int seeds = std::max(1, args.getInt("seeds", 12));
    const int pairs = std::max(1, args.getInt("pairs", 3));
    FGSettings s;
    if (args.has("backend")) parseBackend(args.get("backend"), s.backend);
    std::string err;
    auto fg = createAndInitialize(s, w, h, &err);
    if (!fg) {
        std::fprintf(stderr, "HATA: %s\n", err.c_str());
        return 1;
    }
    std::error_code ec;
    std::filesystem::create_directories(pos[1], ec);
    ThreadPool pool;
    int n = 0;
    // --scenes all: every scene with motion (not SceneCut); default: the original four.
    std::vector<SceneType> scenes = {SceneType::Objects, SceneType::Pan, SceneType::Rotate, SceneType::Fast};
    if (args.get("scenes") == "all") {
        scenes.clear();
        for (int i = 0; i < static_cast<int>(SceneType::Count); ++i)
            if (static_cast<SceneType>(i) != SceneType::SceneCut) scenes.push_back(static_cast<SceneType>(i));
    }
    std::vector<float> times;
    for (const auto& v : tools::split(args.get("times", "0.5"))) times.push_back(std::clamp(static_cast<float>(std::atof(v.c_str())), 0.05f, 0.95f));
    for (SceneType sc : scenes) {
        for (int seed = 100; seed < 100 + seeds; ++seed) {
            SyntheticScene scene(sc, w, h, static_cast<uint32_t>(seed));
            for (int i = 0; i < pairs; ++i) {
                ImageRGBA8 a, b, gt, out;
                scene.render(i * 2.0, a, &pool);
                scene.render(i * 2.0 + 1.0, b, &pool);
                fg->setFrames(a, b);
                for (float t : times) {
                    scene.render(i * 2.0 + t, gt, &pool);
                    fg->interpolate(t, &out);
                    const std::string base = pos[1] + "/sample_" + std::to_string(n++);
                    saveBMP(base + "_a.bmp", a);
                    saveBMP(base + "_b.bmp", b);
                    saveBMP(base + "_out.bmp", out);
                    saveBMP(base + "_gt.bmp", gt);
                }
            }
        }
    }
    std::printf("eğitim verisi: %d örnek, %s (%s)\n", n, pos[1].c_str(), fg->name().c_str());
    return 0;
}

int cmdSelftest() {
    ThreadPool pool;
    SyntheticScene scene(SceneType::Objects, 321, 179, 9);  // odd sizes exercise BMP row padding
    ImageRGBA8 a, b, back;
    scene.render(0, a, &pool);
    const std::string path = "fg_imgtool_selftest.bmp";
    if (!saveBMP(path, a) || !loadBMP(path, back)) {
        std::printf("BMP yazma/okuma BAŞARISIZ\n");
        return 1;
    }
    std::remove(path.c_str());
    const bool roundtrip = psnr(a, back) >= 99.0;
    scene.render(1, b, &pool);
    FGSettings s;
    s.backend = BackendType::CPU;
    std::string err;
    auto fg = createAndInitialize(s, a.width, a.height, &err);
    ImageRGBA8 out, gt;
    fg->setFrames(a, b);
    fg->interpolate(0.5f, &out);
    scene.render(0.5, gt, &pool);
    ImageRGBA8 blend;
    blendImages(a, b, 0.5f, blend);
    const bool better = psnr(out, gt) > psnr(blend, gt);
    std::printf("BMP round trip: %s | ara kare PSNR %.2f dB (karışım %.2f dB): %s\n", roundtrip ? "OK" : "HATA",
                psnr(out, gt), psnr(blend, gt), better ? "OK" : "HATA");
    return roundtrip && better ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    tools::initConsole();
    tools::Args args(argc, argv);
    const auto& pos = args.positional();
    if (pos.empty()) return usage();
    if (pos[0] == "interp") return cmdInterp(args);
    if (pos[0] == "make") return cmdMake(args);
    if (pos[0] == "diff") return cmdDiff(args);
    if (pos[0] == "selftest") return cmdSelftest();
    if (pos[0] == "corpus") return cmdCorpus(args);
    if (pos[0] == "nndata") return cmdNnData(args);
    return usage();
}

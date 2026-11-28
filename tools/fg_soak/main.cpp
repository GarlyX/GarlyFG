// fg_soak - endurance test (Phase 19): keeps re-initializing the interpolator with random scenes,
// resolutions, presets, multipliers and modes (interpolation / extrapolation) for a given time and checks
//   * every pushFrame / interpolate succeeds and the output is not empty (all black),
//   * the process memory does not grow (leaks across re-initializations), measured after a warm-up.
//
//   fg_soak [--seconds 60] [--backend cpu|d3d11] [--adapter N|warp] [--max-growth-mb 64] [--seed 1]

#include <cstdio>
#include <random>

#include "tool_common.hpp"

#if defined(_WIN32)
#include <windows.h>
#include <psapi.h>
#endif

using namespace gfg;

namespace {

double privateMb() {
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    pmc.cb = sizeof(pmc);
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc)))
        return static_cast<double>(pmc.PrivateUsage) / (1024.0 * 1024.0);
#endif
    return 0.0;
}

bool notBlack(const ImageRGBA8& img) {
    for (size_t i = 0; i < img.pixels.size(); i += 4 * 97)
        if (img.pixels[i] > 8 || img.pixels[i + 1] > 8 || img.pixels[i + 2] > 8) return true;
    return false;
}

}  // namespace

int main(int argc, char** argv) {
    tools::initConsole();
    tools::Args args(argc, argv);
    if (args.has("help") || args.has("h")) {
        std::printf("fg_soak [--seconds 60] [--backend cpu|d3d11] [--adapter N|warp] [--max-growth-mb 64] [--seed 1]\n");
        return 0;
    }
    const double seconds = args.getDouble("seconds", 60.0);
    const double maxGrowth = args.getDouble("max-growth-mb", 64.0);
    std::mt19937 rng(static_cast<uint32_t>(args.getInt("seed", 1)));
    FGSettings base;
    if (args.has("backend")) parseBackend(args.get("backend"), base.backend);
    base.adapterIndex = tools::parseAdapter(args);
    ThreadPool pool;

    struct Res { int w, h; };
    const Res resList[] = {{320, 180}, {640, 360}, {960, 540}, {1280, 720}};
    const SceneType scenes[] = {SceneType::Objects, SceneType::Pan, SceneType::Rotate, SceneType::Fast, SceneType::SceneCut};

    std::printf("GarlyFG dayanıklılık testi | %.0f sn | backend %s\n", seconds, toString(base.backend));
    const double start = nowSeconds();
    double warmMb = 0.0, peakMb = 0.0;
    long sessions = 0, frames = 0, generated = 0, failures = 0;
    std::string device;
    while (nowSeconds() - start < seconds) {
        FGSettings s = base;
        const Res r = resList[rng() % 4];
        s.quality = static_cast<QualityPreset>(rng() % 3);
        s.multiplier = 2 + static_cast<int>(rng() % 3);
        s.hudProtection = (rng() % 2) == 0;
        s.fallbackStrength = (rng() % 3) * 0.5f;
        const bool extrapolate = (rng() % 3) == 0;
        std::string err;
        auto fg = createAndInitialize(s, r.w, r.h, &err);
        if (!fg) {
            std::fprintf(stderr, "başlatma hatası: %s\n", err.c_str());
            ++failures;
            break;
        }
        device = fg->deviceName();
        SyntheticScene scene(scenes[rng() % 5], r.w, r.h, static_cast<uint32_t>(rng()));
        ImageRGBA8 frame, out;
        const int pairs = 3 + static_cast<int>(rng() % 6);
        for (int i = 0; i <= pairs; ++i) {
            scene.render(static_cast<double>(i), frame, &pool);
            fg->pushFrame(frame);
            ++frames;
            if (i == 0) continue;
            for (int k = 1; k < s.multiplier; ++k) {
                const float t = static_cast<float>(k) / s.multiplier + (extrapolate ? 1.0f : 0.0f);
                if (!fg->interpolate(t, &out) || !notBlack(out)) ++failures;
                ++generated;
            }
        }
        ++sessions;
        const double mb = privateMb();
        if (sessions == 20) warmMb = mb;  // allocators / driver caches settle during the first sessions
        peakMb = std::max(peakMb, mb);
        if (sessions % 50 == 0)
            std::printf("  %5.0f sn | %ld oturum | %ld kare | bellek %.1f MB\n", nowSeconds() - start, sessions, frames, mb);
    }
    const double endMb = privateMb();
    const double growth = warmMb > 0.0 ? endMb - warmMb : 0.0;
    const bool memOk = warmMb <= 0.0 || growth <= maxGrowth;
    std::printf("\n%s | %ld oturum, %ld gerçek, %ld üretilmiş kare | hata %ld | bellek ısınma %.1f MB, son %.1f MB, "
                "tepe %.1f MB, artış %+.1f MB (sınır %.0f)\n",
                device.c_str(), sessions, frames, generated, failures, warmMb, endMb, peakMb, growth, maxGrowth);
    const bool ok = failures == 0 && memOk && sessions > 0;
    std::printf("SONUÇ: %s\n", ok ? "dayanıklılık testi geçti" : "dayanıklılık testi BAŞARISIZ");
    return ok ? 0 : 1;
}

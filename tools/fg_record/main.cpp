// fg_record - records consecutive frames of a window into a corpus for `fg_quality --corpus`.
//
//   fg_record --window "başlık" --frames 120 --out KLASÖR
//
// Record the game at twice (stride 2) or four times (stride 4) the frame rate you want to evaluate
// (`--stride 2,3,4` measures several multipliers from one recording, `--corpus-dir` batches recordings):
// e.g. a 120 FPS recording evaluated with --stride 2 measures 60 -> 120 FPS frame generation, the
// recorded in-between frames being the ground truth. Only record content you are allowed to use.

#include <windows.h>

#include <cstdio>

#include "garlyfg/live.hpp"
#include "tool_common.hpp"

using namespace gfg;

int main(int argc, char** argv) {
    tools::initConsole();
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    tools::Args args(argc, argv);
    if (args.has("help") || !args.has("window") || !args.has("out")) {
        std::printf("fg_record --window \"başlık\" --out KLASÖR [--frames 120] [--screen]\n"
                    "  --screen: pencerenin üstünde ekranda görüneni kaydet (GarlyFG overlay'i ve sayacı dahil)\n");
        return args.has("help") ? 0 : 2;
    }
    const CaptureWindowInfo win = findCaptureWindow(args.get("window"));
    if (!win.hwnd) {
        std::fprintf(stderr, "HATA: pencere bulunamadı: %s\n", args.get("window").c_str());
        return 1;
    }
    const int frames = std::max(3, args.getInt("frames", 120));
    std::printf("Kaydediliyor: '%s' (%dx%d), %d kare...\n", win.title.c_str(), win.width, win.height, frames);
    std::fflush(stdout);
    Corpus corpus;
    std::string err;
    // --screen: what the monitor shows over the window (GarlyFG's overlay included), for visual checks of game mode.
    const bool screen = args.has("screen");
    if (!(screen ? recordScreen(win.hwnd, frames, corpus, &err) : recordWindow(win.hwnd, frames, corpus, &err))) {
        std::fprintf(stderr, "HATA: %s\n", err.c_str());
        return 1;
    }
    const std::string dir = args.get("out");
    CreateDirectoryA(dir.c_str(), nullptr);
    if (!saveCorpus(dir, corpus, &err)) {
        std::fprintf(stderr, "HATA: %s\n", err.c_str());
        return 1;
    }
    // Timing summary: the corpus is only useful if frames are evenly spaced.
    double minDt = 1e9, maxDt = 0, sum = 0;
    for (size_t i = 1; i < corpus.times.size(); ++i) {
        const double dt = corpus.times[i] - corpus.times[i - 1];
        minDt = std::min(minDt, dt);
        maxDt = std::max(maxDt, dt);
        sum += dt;
    }
    const double mean = corpus.times.size() > 1 ? sum / (corpus.times.size() - 1) : 0.0;
    std::printf("%zu kare yazıldı: %s | ort. %.2f ms (%.1f FPS), min %.2f ms, maks %.2f ms\n", corpus.frames.size(),
                dir.c_str(), mean * 1000, mean > 0 ? 1.0 / mean : 0.0, minDt * 1000, maxDt * 1000);
    std::printf("Değerlendirme: fg_quality --corpus %s --stride 2,3,4\n"
                "Birden çok kayıt: hepsini aynı üst klasöre koyun, fg_quality --corpus-dir ÜST_KLASÖR --stride 2,3,4\n",
                dir.c_str());
    return 0;
}

// fg_latency - end-to-end latency: from the moment a (test) game presents a frame to the moment it is
// visible on the monitor, through whatever pipeline is active (no GarlyFG / GarlyFG game mode).
//
//   1) fg_testwindow --fps 60 --flash 30 --flash-log flash.txt --flash-patch
//      (--flash-patch: a centre square instead of a white frame - a full white frame is a scene cut, which
//       GarlyFG shows at once in every latency mode; the patch keeps interpolation / extrapolation running)
//   2) (optional) garlyfg --capture "GarlyFG Test" -m 2
//   3) fg_latency --window "GarlyFG Test" --flash-log flash.txt --seconds 10
//
// Measured with a monitor capture (what DWM really composed). The capture adds its own constant
// delay, so compare runs (baseline vs GarlyFG modes) rather than reading absolute values.

#include <windows.h>

#include <cstdio>

#include "garlyfg/live.hpp"
#include "tool_common.hpp"

using namespace gfg;

int main(int argc, char** argv) {
    tools::initConsole();
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    tools::Args args(argc, argv);
    if (args.has("help") || !args.has("flash-log")) {
        std::printf("fg_latency --flash-log DOSYA [--window \"GarlyFG Test\"] [--seconds 10] [--label ad]\n");
        return args.has("help") ? 0 : 2;
    }
    const CaptureWindowInfo win = findCaptureWindow(args.get("window", "GarlyFG Test"));
    if (!win.hwnd) {
        std::fprintf(stderr, "HATA: pencere bulunamadı\n");
        return 1;
    }
    LatencyReport r;
    std::string err;
    if (!measureFlashLatency(win.hwnd, args.get("flash-log"), args.getDouble("seconds", 10.0), r, &err)) {
        std::fprintf(stderr, "HATA: %s\n", err.c_str());
        return 1;
    }
    std::printf("%s: örnek %d | ort %.1f ms | medyan %.1f ms | p95 %.1f ms | min %.1f | maks %.1f | eşleşmeyen %d\n",
                args.get("label", "gecikme").c_str(), r.samples, r.meanMs, r.medianMs, r.p95Ms, r.minMs, r.maxMs,
                r.unmatched);
    std::printf("result label=%s samples=%d mean_ms=%.3f median_ms=%.3f p95_ms=%.3f\n", args.get("label", "x").c_str(),
                r.samples, r.meanMs, r.medianMs, r.p95Ms);
    return 0;
}

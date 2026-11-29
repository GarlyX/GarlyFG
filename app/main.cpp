#include "app.hpp"
#include "diagnostics.hpp"

#include <cstdio>
#include <iostream>

using namespace gfg;
using namespace gfg::app;

int main(int argc, char** argv) {
#if defined(_WIN32)
    SetConsoleOutputCP(CP_UTF8);
    // Physical pixel coordinates for window capture / overlay placement.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
#endif
    CliOptions cli;
    std::string err;
    if (!parseCli(argc, argv, cli, err)) {
        std::cerr << "HATA: " << err << "\n\n";
        printHelp();
        return 2;
    }
    if (cli.help) {
        printHelp();
        return 0;
    }
    diag::installCrashHandler();
    if (cli.diag) {
        const std::string path = diag::writeReport();
        std::printf(path.empty() ? "HATA: tanı raporu yazılamadı\n" : "Tanı raporu: %s\n", path.c_str());
        return path.empty() ? 1 : 0;
    }
    if (cli.crashTest) {
        volatile int* p = nullptr;
        *p = 42;  // deliberate access violation: the crash handler must write a minidump
    }
    if (cli.uiTest) return runUiTest(cli);  // also with --capture: the UI's game mode path against that window
#if defined(GARLYFG_HAS_LIVE)
    if (cli.listWindows) return runListWindows();
    if (!cli.measureFps.empty()) return runMeasureFps(cli);
    if (!cli.capture.empty()) return runCapture(cli);
#endif
    if (cli.headless) return runHeadless(cli);
    return runInteractive(cli);
}

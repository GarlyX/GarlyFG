#include "app.hpp"
#include "diagnostics.hpp"

#include <cstdio>
#include <iostream>

using namespace gfg;
using namespace gfg::app;

#if defined(_WIN32) && defined(GARLYFG_GUI_SUBSYSTEM)
// garlyfg.exe is a windowed program (no console window when double-clicked). Its command line modes write to the
// console it was started from, unless the output is already redirected to a file or pipe. garlyfg-cli.exe is the
// same program as a console application, for scripts that must wait for it.
static void attachParentConsole() {
    const bool outRedirected = GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) != FILE_TYPE_UNKNOWN;
    const bool errRedirected = GetFileType(GetStdHandle(STD_ERROR_HANDLE)) != FILE_TYPE_UNKNOWN;
    if (outRedirected && errRedirected) return;
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) return;
    std::FILE* f = nullptr;
    if (!outRedirected) freopen_s(&f, "CONOUT$", "w", stdout);
    if (!errRedirected) freopen_s(&f, "CONOUT$", "w", stderr);
    std::cout.clear();
    std::cerr.clear();
    std::printf("\n");  // the shell prompt has already been printed: start on a new line
}
#endif

int main(int argc, char** argv) {
#if defined(_WIN32)
    // Physical pixel coordinates for window capture / overlay placement; per-monitor DPI for the GUI.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
#endif
    CliOptions cli;
    std::string err;
    const bool parsed = parseCli(argc, argv, cli, err);
    const bool consoleMode = !parsed || cli.help || cli.diag || cli.crashTest || cli.uiTest || cli.headless
#if defined(GARLYFG_HAS_LIVE)
                             || cli.listWindows || !cli.measureFps.empty() || !cli.capture.empty()
#endif
        ;
#if defined(_WIN32) && defined(GARLYFG_GUI_SUBSYSTEM)
    if (consoleMode) attachParentConsole();
#endif
#if defined(_WIN32)
    if (consoleMode) SetConsoleOutputCP(CP_UTF8);
#endif
    if (!parsed) {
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
    if (cli.uiTest) return runUiTest(cli);  // also with --capture: the GUI's game mode path against that window
#if defined(GARLYFG_HAS_LIVE)
    if (cli.listWindows) return runListWindows();
    if (!cli.measureFps.empty()) return runMeasureFps(cli);
    if (!cli.capture.empty()) return runCapture(cli);
#endif
    if (cli.headless) return runHeadless(cli);
    return runInteractive(cli);
}

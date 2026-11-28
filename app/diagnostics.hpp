#pragma once
// Crash dumps and the diagnostic report (Phase 19).
#include <string>

namespace gfg::diag {

// %LOCALAPPDATA%/GarlyFG (log, crash dumps, reports).
std::string dataDir();
// Unhandled exceptions write a minidump to <dataDir>/crash/garlyfg_<time>.dmp (Windows).
void installCrashHandler();
// Writes garlyfg_tani_<time>.txt (version, OS, GPUs, HAGS / HDR / refresh, settings, profiles, last log lines,
// crash dumps) into outDir (default dataDir()); returns its path, empty on failure.
std::string writeReport(const std::string& outDir = {});

}  // namespace gfg::diag

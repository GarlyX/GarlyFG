#pragma once
// Local-only session journal and summary; no network or telemetry.

#include <cstdint>
#include <string>
#include <vector>

namespace gfg::app {

enum class LogLevel { Info, Warning, Error };
const char* toString(LogLevel level);

struct SessionSummary {
    double averageCaptureFps = 0.0, averageOutputFps = 0.0, p1OutputFps = 0.0;
    double averageLatencyMs = 0.0, averageDisplayLatencyMs = 0.0;
    uint64_t realFrames = 0, generatedFrames = 0, droppedCaptures = 0, sceneCuts = 0;
    int recoveries = 0;
    std::string device, captureApi;
    bool hdr = false;
};

double percentile1(std::vector<double> fpsSamples);

class SessionLog {
public:
    SessionLog(std::string game, std::string settings, std::string baseDirectory = {});
    void log(LogLevel level, const std::string& message);
    void info(const std::string& message) { log(LogLevel::Info, message); }
    void warning(const std::string& message) { log(LogLevel::Warning, message); }
    void error(const std::string& message) { log(LogLevel::Error, message); }
    std::string write(const SessionSummary& summary);
    const std::string& path() const { return path_; }

private:
    std::string game_, settings_, directory_, path_;
    std::vector<std::string> lines_;
};

}  // namespace gfg::app

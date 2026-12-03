#pragma once
// Game mode measurements for the Telemetri page: one sample per second while game mode runs (last hour), statistics
// over a time window, game mode sessions and notable events, CSV export.

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#if defined(GARLYFG_HAS_LIVE)
#include "garlyfg/live.hpp"
#endif

namespace gfg::gui {

struct TelemetrySample {
    double t = 0;  // seconds (nowSeconds clock)
    float outFps = 0, realFps = 0, ratio = 0;
    float latencyMs = 0, displayMs = 0, presentMs = 0;
    float motionMs = 0, interpMs = 0, workMs = 0, budgetMs = 0;
    float frameMs = 0, worstMs = 0;  // output frame time (1000 / outFps) and the longest interval of that second
    float vramMb = 0, uneven = 0;
    float flowLevel = 0;
};

struct TelemetryEvent {
    double t = 0;
    int kind = 0;  // 0 session start, 1 flow scale change, 2 scene cut, 3 recovery, 4 settings change
    std::string text;
};

class Telemetry {
public:
    using Field = float TelemetrySample::*;
    struct Stat {
        float cur = 0, min = 0, avg = 0, max = 0;
        bool valid = false;
    };

#if defined(GARLYFG_HAS_LIVE)
    // Adds a sample if a second has passed since the last one; new session after a gap.
    void update(double now, const LiveStats& s, const std::string& game, const std::string& mode);
#endif
    void reset();
    bool empty() const { return samples_.empty(); }
    const std::deque<TelemetrySample>& samples() const { return samples_; }
    // Samples / values of the last windowSec seconds (<= 0: all).
    std::vector<float> values(Field f, double windowSec) const;
    Stat stat(Field f, double windowSec) const;
    double latest() const { return samples_.empty() ? 0.0 : samples_.back().t; }
    double sessionSeconds() const;  // length of the current (last) session
    struct Session {
        double start, end;
    };
    const std::vector<Session>& sessions() const { return sessions_; }
    const std::vector<TelemetryEvent>& events() const { return events_; }
    const std::string& game() const { return game_; }
    const std::string& mode() const { return mode_; }
    uint64_t realFrames() const { return realFrames_; }
    uint64_t generatedFrames() const { return generatedFrames_; }
    uint64_t droppedCaptures() const { return dropped_; }
    // Writes all samples as CSV (semicolon separated, decimal point); returns false on error.
    bool exportCsv(const std::string& path) const;

private:
    std::deque<TelemetrySample> samples_;
    std::vector<Session> sessions_;
    std::vector<TelemetryEvent> events_;
    std::string game_, mode_;
    uint64_t realFrames_ = 0, generatedFrames_ = 0, dropped_ = 0, lastCuts_ = 0;
    uint64_t realBase_ = 0, generatedBase_ = 0, droppedBase_ = 0, lastReal_ = 0;  // totals of earlier restarts
    int lastRecoveries_ = 0, lastFlow_ = -1;
};

}  // namespace gfg::gui

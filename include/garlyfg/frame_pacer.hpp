#pragma once
// Frame pacing: spreads generated + real frames evenly across the predicted
// real-frame interval so the output cadence is smooth even when input jitters.

#include <vector>

namespace gfg {

class FramePacer {
public:
    // latencyBias: 0 = smoothest cadence (queue may hold ~1 interval),
    //              0.1+ = lowest latency (cadence follows input jitter more).
    explicit FramePacer(int multiplier = 2, double latencyBias = 0.03);
    void reset(int multiplier);
    void setLatencyBias(double b) { latencyBias_ = b; }

    // A real frame arrived at `arrival` (seconds) and its generated frames are ready
    // `processing` seconds later. Fills `presentTimes` with `multiplier` timestamps:
    // [gen 1 .. gen N-1, real].
    // framesSincePrev: source frames since the previous call (1 + frames the consumer skipped).
    // Without it a consumer that falls behind measures a doubled interval and stays behind.
    void onRealFrame(double arrival, double processing, std::vector<double>& presentTimes, int framesSincePrev = 1);

    double estimatedInterval() const { return interval_; }
    double queueLatency() const { return lastLatency_; }  // present(real) - arrival

private:
    int multiplier_ = 2;
    double latencyBias_ = 0.03;
    bool hasPrev_ = false;
    int samples_ = 0;
    double lastArrival_ = 0.0;
    double interval_ = 1.0 / 60.0;
    double nextSlot_ = 0.0;
    double lastLatency_ = 0.0;
};

// Statistics of a presented frame sequence (used by tools / UI).
struct PacingStats {
    double meanMs = 0, stddevMs = 0, p99Ms = 0, maxMs = 0;
    double avgFps = 0, onePercentLowFps = 0;
    int stutters = 0;  // intervals > 1.5x the median
    int frames = 0;
};
PacingStats computePacingStats(const std::vector<double>& presentTimes);

}  // namespace gfg

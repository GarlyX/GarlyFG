#pragma once
// Frame pacing: spreads generated + real frames evenly across the predicted
// real-frame interval so the output cadence is smooth even when input jitters.
//
// Phase 11: optional display (vblank) model. A frame presented between two refreshes is only
// shown at the next one, so present-time jitter turns into whole-refresh jitter on screen. With
// setDisplay() the pacer aims every frame at a specific refresh (presenting just before it) and
// drops generated frames that would collide on the same refresh (output > refresh rate).

#include <vector>

namespace gfg {

struct PresentSlot {
    double time = 0;  // when to call Present (seconds, steady/QPC clock)
    float t = 1.0f;   // content position between the previous (0) and the current (1) real frame
};

class FramePacer {
public:
    // latencyBias: 0 = smoothest cadence (queue may hold ~1 interval),
    //              0.1+ = lowest latency (cadence follows input jitter more).
    explicit FramePacer(int multiplier = 2, double latencyBias = 0.03);
    void reset(int multiplier);
    void setLatencyBias(double b) { latencyBias_ = b; }

    // Display timing (DwmGetCompositionTimingInfo): refresh period and the time of one vblank.
    // period <= 0 disables snapping. margin: how long before the vblank a frame must be presented.
    void setDisplay(double period, double vblankTime, bool snap, double margin = 0.0015);
    double displayPeriod() const { return period_; }

    // A real frame arrived at `arrival` (seconds) and its generated frames are ready
    // `processing` seconds later. Fills `slots` in presentation order; the last slot is the real
    // frame (t = 1). With display snapping, colliding generated frames are omitted.
    // framesSincePrev: source frames since the previous call (1 + frames the consumer skipped).
    // Without it a consumer that falls behind measures a doubled interval and stays behind.
    void onRealFrame(double arrival, double processing, std::vector<PresentSlot>& slots, int framesSincePrev = 1);
    // Compatibility form: present times only (multiplier entries unless snapping dropped some).
    void onRealFrame(double arrival, double processing, std::vector<double>& presentTimes, int framesSincePrev = 1);

    double estimatedInterval() const { return interval_; }
    double queueLatency() const { return lastLatency_; }  // present(real) - arrival
    int droppedByDisplay() const { return droppedByDisplay_; }

private:
    double vblankAtOrAfter(double t) const;

    int multiplier_ = 2;
    double latencyBias_ = 0.03;
    bool hasPrev_ = false;
    int samples_ = 0;
    double lastArrival_ = 0.0;
    double interval_ = 1.0 / 60.0;
    double nextSlot_ = 0.0;
    double lastLatency_ = 0.0;
    // display model
    double period_ = 0.0, vblank_ = 0.0, margin_ = 0.0015;
    bool snap_ = false;
    double lastVblank_ = -1.0;
    int droppedByDisplay_ = 0;
};

// Statistics of a presented frame sequence (used by tools / UI).
struct PacingStats {
    double meanMs = 0, stddevMs = 0, p99Ms = 0, maxMs = 0;
    double avgFps = 0, onePercentLowFps = 0;
    int stutters = 0;  // intervals > 1.5x the median
    int frames = 0;
};
PacingStats computePacingStats(const std::vector<double>& presentTimes);

// Display model: maps present times to the refresh at which each frame becomes visible
// (first vblank >= present + margin); frames superseded before their refresh are not shown.
// Returns the visible frames' display times.
std::vector<double> displayedTimes(const std::vector<double>& presentTimes, double period, double vblankTime,
                                   double margin = 0.0015);

}  // namespace gfg

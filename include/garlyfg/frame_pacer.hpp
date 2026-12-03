#pragma once
// Frame pacing: spreads generated + real frames evenly across the predicted
// real-frame interval so the output cadence is smooth even when input jitters.
//
// Phase 11: optional display (vblank) model. A frame presented between two refreshes is only
// shown at the next one, so present-time jitter turns into whole-refresh jitter on screen. With
// setDisplay() the pacer aims every frame at a specific refresh (presenting just before it) and
// drops generated frames that would collide on the same refresh (output > refresh rate).

//
// Phase 10: target-FPS (adaptive) mode. Instead of a fixed multiplier the output runs on a fixed
// grid of 1 / targetFps (e.g. the display refresh rate) and every slot gets its own content position
// t, so 47 FPS -> 200 Hz works as a fractional ~4.26x multiplier with perfectly even output.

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

    // Target-FPS mode: targetFps > 0 replaces the fixed multiplier with an output grid of 1 / targetFps.
    // The generated-frame count per real frame is capped at maxRatio - 1 (GPU budget / quality).
    // 0 returns to the fixed multiplier.
    void setTarget(double targetFps, double maxRatio = 8.0);
    double targetFps() const { return targetFps_; }
    // Extrapolation (Phase 14): the real frame is presented first (t = 1), the generated frames after it are
    // predictions (t = 1 + k/m). Saves about one real-frame interval of latency compared to interpolation.
    void setExtrapolate(bool e) { extrapolate_ = e; }
    // The next real frame is shown alone (its generated frames are dropped): when extrapolation switches to
    // interpolation, the in-between frames of that pair lie before what the predicted frames already showed.
    void skipGeneratedOnce() { skipOnce_ = true; }
    bool extrapolate() const { return extrapolate_; }
    bool adaptive() const { return targetFps_ > 0.0; }
    // Output frames per real frame currently produced (multiplier, or source interval * target, capped).
    double effectiveRatio() const;
    // Measured cost of one Present (seconds, 0 = unknown). Target-FPS mode caps the ratio so that the presents of one
    // real frame fit in ~85 % of the source interval: a saturated GPU made each Present take 4-14 ms, the loop fell
    // behind, and a ratio derived from the consumer's (slowing) pace climbed to 8x (The Last of Us: 4 real FPS).
    void setPresentCost(double seconds) { presentCost_ = std::max(0.0, seconds); }
    // Real frames presented alone because they followed a hitch (gap > 4 source intervals) or a stale capture.
    int resyncs() const { return resyncs_; }
    // A captured frame this old at `now` is stale: the capture's frame pool filled up while the loop was stuck (a slow
    // Present) and dropped the newer frames, so the newest one it hands out is hundreds of ms old. The caller should
    // wait briefly for a fresh frame instead. Limit: 2 source intervals + 10 ms.
    bool isStale(double arrival, double now) const { return hasPrev_ && now - arrival > staleLimit(); }
    double staleLimit() const { return 2.0 * interval_ + 0.010; }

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
    void emitFixed(double start, std::vector<PresentSlot>& slots) const;
    void emitTarget(double start, double ready, std::vector<PresentSlot>& slots);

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
    // target mode
    double targetFps_ = 0.0, maxRatio_ = 8.0;
    bool extrapolate_ = false;
    bool skipOnce_ = false;
    // Interval between the frames the consumer actually processed (no division by skipped frames, zero
    // deltas included: WGC timestamps are quantized and two captures can share one). Target mode covers
    // exactly this span per real frame, so the output rate equals the target however many frames are skipped.
    double procInterval_ = 1.0 / 60.0;
    double gridNext_ = -1.0;  // content offset of the next output frame (<= 0: not started)
    double presentCost_ = 0.0;
    int hitchRun_ = 0;   // consecutive frames after a long gap (3 in a row: the source really slowed down)
    int resyncs_ = 0;
    double ratioCap() const;  // target mode: output frames per real frame allowed now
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

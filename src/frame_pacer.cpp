#include "garlyfg/frame_pacer.hpp"

#include <algorithm>
#include <cmath>

namespace gfg {

FramePacer::FramePacer(int multiplier, double latencyBias) : latencyBias_(latencyBias) { reset(multiplier); }

void FramePacer::reset(int multiplier) {
    multiplier_ = std::max(1, multiplier);
    hasPrev_ = false;
    samples_ = 0;
    lastArrival_ = 0.0;
    interval_ = 1.0 / 60.0;
    nextSlot_ = 0.0;
    lastLatency_ = 0.0;
}

void FramePacer::onRealFrame(double arrival, double processing, std::vector<double>& presentTimes,
                             int framesSincePrev) {
    presentTimes.clear();
    if (hasPrev_) {
        const double dt = (arrival - lastArrival_) / std::max(1, framesSincePrev);
        if (dt > 0.0 && samples_++ == 0) {
            interval_ = dt;  // first measurement: adopt directly instead of easing from the default
        } else if (dt > 0.0) {
            // EMA of the real frame interval; spikes (> 3x) are clamped so one hitch
            // does not stretch the cadence of the following frames.
            const double clamped = std::min(dt, interval_ * 3.0);
            interval_ += (clamped - interval_) * 0.1;
        }
    } else {
        interval_ = 1.0 / 60.0;
    }
    lastArrival_ = arrival;
    const double ready = arrival + processing;
    double start = hasPrev_ ? std::max(ready, nextSlot_) : ready;
    // Latency control: drift the cadence towards the earliest possible slot by a fraction
    // of the queueing lag per frame, and hard-resync if the queue grew beyond 1.5 intervals.
    if (start > ready) start -= (start - ready) * latencyBias_;
    if (start - ready > 1.5 * interval_) start = ready + interval_;
    const double step = interval_ / multiplier_;
    for (int k = 0; k < multiplier_; ++k) presentTimes.push_back(start + k * step);
    nextSlot_ = start + interval_;
    lastLatency_ = presentTimes.back() - arrival;
    hasPrev_ = true;
}

PacingStats computePacingStats(const std::vector<double>& t) {
    PacingStats s;
    s.frames = static_cast<int>(t.size());
    if (t.size() < 3) return s;
    std::vector<double> iv;
    iv.reserve(t.size() - 1);
    for (size_t i = 1; i < t.size(); ++i) iv.push_back((t[i] - t[i - 1]) * 1000.0);
    double sum = 0, sq = 0;
    for (double v : iv) { sum += v; sq += v * v; }
    s.meanMs = sum / iv.size();
    s.stddevMs = std::sqrt(std::max(0.0, sq / iv.size() - s.meanMs * s.meanMs));
    std::vector<double> sorted = iv;
    std::sort(sorted.begin(), sorted.end());
    const double median = sorted[sorted.size() / 2];
    s.p99Ms = sorted[std::min(sorted.size() - 1, static_cast<size_t>(sorted.size() * 0.99))];
    s.maxMs = sorted.back();
    s.avgFps = s.meanMs > 0 ? 1000.0 / s.meanMs : 0;
    const size_t worstN = std::max<size_t>(1, sorted.size() / 100);
    double worst = 0;
    for (size_t i = sorted.size() - worstN; i < sorted.size(); ++i) worst += sorted[i];
    worst /= worstN;
    s.onePercentLowFps = worst > 0 ? 1000.0 / worst : 0;
    for (double v : iv) if (v > 1.5 * median) ++s.stutters;
    return s;
}

}  // namespace gfg

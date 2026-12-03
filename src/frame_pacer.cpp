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
    lastVblank_ = -1.0;
    droppedByDisplay_ = 0;
    gridNext_ = -1.0;
    procInterval_ = 1.0 / 60.0;
    hitchRun_ = 0;
    resyncs_ = 0;
}

void FramePacer::setTarget(double targetFps, double maxRatio) {
    if (targetFps != targetFps_) gridNext_ = -1.0;
    targetFps_ = std::max(0.0, targetFps);
    maxRatio_ = std::max(1.0, maxRatio);
}

double FramePacer::ratioCap() const {
    // From the SOURCE interval (capture timestamps / source frames), never from the consumer's pace: when the presents
    // slowed the loop down, the processed-frame interval grew, the ratio followed it and made every real frame cost
    // even more presents - a positive feedback that locked "Ekrana uyarla" at 8x (The Last of Us: 4.2 real FPS, 970 ms).
    double cap = std::clamp(interval_ * targetFps_, 1.0, maxRatio_);
    // The presents of one real frame must fit in the source interval, or the loop falls behind and skips frames.
    if (presentCost_ > 0.0) cap = std::min(cap, std::max(1.0, 0.85 * interval_ / presentCost_));
    return cap;
}

double FramePacer::effectiveRatio() const {
    if (!adaptive()) return multiplier_;
    return ratioCap();
}

void FramePacer::emitFixed(double start, std::vector<PresentSlot>& slots) const {
    const double step = interval_ / multiplier_;
    for (int k = 0; k < multiplier_; ++k) {
        PresentSlot s;
        s.time = start + k * step;
        s.t = extrapolate_ ? 1.0f + static_cast<float>(k) / static_cast<float>(multiplier_)
                           : static_cast<float>(k + 1) / static_cast<float>(multiplier_);
        slots.push_back(s);
    }
}

void FramePacer::emitTarget(double start, double /*ready*/, std::vector<PresentSlot>& slots) {
    // Fractional multiplier: output frames are `step` apart (1 / target, at most maxRatio per real frame).
    // u is the content offset inside this real interval (0 = previous real frame, interval = this one);
    // the slot that shows u is presented at start + u - step, like the fixed multiplier
    // (u = step .. interval). The phase carries over to the next real frame, so the output stays an even
    // `step` cadence whatever the source rate, and a late real frame shifts slots instead of losing them.
    // A consumer that falls behind (processes every other source frame) covers a longer span with the same number of
    // output frames: the output rate drops with it instead of asking for even more presents.
    const double span = procInterval_;
    const double step = std::max(1.0 / targetFps_, span / ratioCap());
    if (gridNext_ <= 0.0 || gridNext_ > step + 1e-9) gridNext_ = step;  // (re)start: first slot one step in
    double u = gridNext_;
    while (u <= span + 1e-9) {
        PresentSlot s;
        s.time = start + u - step;
        s.t = extrapolate_ ? static_cast<float>(std::clamp(1.0 + (u - step) / span, 1.0, 2.0))
                           : static_cast<float>(std::clamp(u / span, 1.0 / 64.0, 1.0));
        slots.push_back(s);
        u += step;
    }
    gridNext_ = u - span;  // in (0, step]
}

void FramePacer::setDisplay(double period, double vblankTime, bool snap, double margin) {
    period_ = period;
    vblank_ = vblankTime;
    snap_ = snap && period > 0.0;
    margin_ = std::clamp(margin, 0.0, period > 0 ? period * 0.5 : margin);
}

double FramePacer::vblankAtOrAfter(double t) const {
    const double k = std::ceil((t - vblank_) / period_ - 1e-9);
    return vblank_ + k * period_;
}

void FramePacer::onRealFrame(double arrival, double processing, std::vector<PresentSlot>& slots, int framesSincePrev) {
    slots.clear();
    // A hitch (the game stalled, or this loop did - a slow first Present, a stale capture): the pair spans far more
    // than one frame. Interpolating it spread a jump of hundreds of ms over the following slots and the stretched
    // interval estimate held the next frames back (start-up of The Last of Us: 1x output, 100-730 ms). The real frame is
    // shown at once instead, alone, and the estimates are left alone; only three long gaps in a row mean that the source
    // really slowed down.
    bool resync = false;
    if (hasPrev_ && samples_ >= 1) {
        const double gap = (arrival - lastArrival_) / std::max(1, framesSincePrev);
        if (gap > 4.0 * interval_ && arrival - lastArrival_ > 0.05) {
            if (++hitchRun_ < 3) resync = true;
            else {
                interval_ = gap;
                procInterval_ = arrival - lastArrival_;
                hitchRun_ = 0;
            }
        } else {
            hitchRun_ = 0;
        }
    }
    if (resync) {
        ++resyncs_;
        lastArrival_ = arrival;
        const double ready = arrival + processing;
        PresentSlot s;
        s.time = ready;
        s.t = 1.0f;
        slots.push_back(s);
        nextSlot_ = ready + (adaptive() ? procInterval_ : interval_);
        gridNext_ = -1.0;
        skipOnce_ = false;
        if (snap_) {
            double vb = vblankAtOrAfter(ready + margin_);
            if (vb <= lastVblank_ + 1e-6) vb = lastVblank_ + period_;
            slots.back().time = vb - margin_;
            lastVblank_ = vb;
        }
        lastLatency_ = std::max(slots.back().time, ready) - arrival;
        return;
    }
    if (hasPrev_) {
        const double raw = std::max(0.0, arrival - lastArrival_);
        // The first measurements are taken directly, keeping the shortest: the very first pair often spans a start-up
        // stall (the first Present of a new overlay took 400 ms while The Last of Us filled the GPU), and adopting it as
        // the frame interval spread the slots over 400 ms and needed ~6 s of easing to recover.
        if (samples_ == 0) procInterval_ = raw > 0.0 ? raw : procInterval_;
        else if (samples_ < 4 && raw > 0.0) procInterval_ = std::min(procInterval_, raw);
        else procInterval_ += (std::min(raw, procInterval_ * 3.0) - procInterval_) * 0.1;
        const double dt = (arrival - lastArrival_) / std::max(1, framesSincePrev);
        if (dt > 0.0 && samples_ == 0) {
            interval_ = dt;  // first measurement: adopt directly instead of easing from the default
            ++samples_;
        } else if (dt > 0.0 && samples_ < 4) {
            interval_ = std::min(interval_, dt);
            ++samples_;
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
    const double span = adaptive() ? procInterval_ : interval_;
    if (start - ready > 1.5 * span) start = ready + span;
    // Extrapolating, the real frame is shown as soon as it is ready and the predicted frames follow it: holding it
    // for an even cadence cost up to half a game frame (The Last of Us, uneven 27-34 FPS: 14-20 ms to the display).
    if (extrapolate_) start = ready;
    if (adaptive()) emitTarget(start, ready, slots);
    else emitFixed(start, slots);
    nextSlot_ = start + (adaptive() ? procInterval_ : interval_);
    if (skipOnce_) {
        skipOnce_ = false;
        if (slots.size() > 1) slots.erase(slots.begin(), slots.end() - 1);  // the last slot is the real frame
    }

    if (snap_ && !adaptive() && !slots.empty()) {
        // Aim each frame at a refresh: present `margin` before the vblank it should be shown at. The real frame
        // (last slot) keeps the first refresh it can make; the generated frames get the free refreshes before
        // it. When there are fewer free refreshes than generated frames (output above the refresh rate, or a
        // late real frame), an evenly spaced subset is shown and the rest dropped - dropping them one by one
        // against the previous refresh used to discard every generated frame once the real frames had been
        // pushed a refresh late (3x at 80-88 FPS on 200 Hz: output = game FPS).
        const PresentSlot realSlot = slots.back();
        double realVb = vblankAtOrAfter(std::max(realSlot.time, ready) + margin_);
        if (realVb <= lastVblank_ + 1e-6) realVb = lastVblank_ + period_;
        const int generated = static_cast<int>(slots.size()) - 1;
        double firstVb = generated > 0 ? vblankAtOrAfter(std::max(slots.front().time, ready) + margin_) : realVb;
        if (firstVb <= lastVblank_ + 1e-6) firstVb = lastVblank_ + period_;
        const int freeVb = std::max(0, static_cast<int>(std::floor((realVb - firstVb) / period_ + 1e-6)));
        std::vector<PresentSlot> snapped;
        double prevVb = lastVblank_;
        if (generated > 0 && freeVb > 0) {
            const int keep = std::min(generated, freeVb);
            for (int k = 0; k < keep; ++k) {
                // k-th kept generated frame: evenly spread over the generated ones
                const int idx = keep == generated ? k : static_cast<int>(std::lround((k + 1.0) * generated / (keep + 1.0))) - 1;
                const PresentSlot& g = slots[static_cast<size_t>(std::clamp(idx, 0, generated - 1))];
                double vb = std::max(vblankAtOrAfter(std::max(g.time, ready) + margin_), prevVb + period_);
                if (vb >= realVb - 1e-6) break;
                PresentSlot out = g;
                out.time = vb - margin_;
                snapped.push_back(out);
                prevVb = vb;
            }
        }
        droppedByDisplay_ += generated - static_cast<int>(snapped.size());
        PresentSlot r = realSlot;
        r.time = realVb - margin_;
        snapped.push_back(r);
        lastVblank_ = realVb;
        slots.swap(snapped);
    }
    // Latency of the real frame: the last slot when interpolating, the slot showing t = 1 when extrapolating.
    lastLatency_ = 0.0;
    if (!slots.empty()) {
        const PresentSlot* real = &slots.back();
        if (extrapolate_) {
            real = &slots.front();
            for (const PresentSlot& sl : slots)
                if (sl.t <= 1.0005f) { real = &sl; break; }
        }
        // Interpolated content at t belongs to arrival - (1 - t) * interval: in target-FPS mode the last slot is
        // often not t = 1 and may be scheduled before this arrival, so "time - arrival" alone could go negative.
        const double contentAge = extrapolate_ ? 0.0 : (1.0 - std::min(1.0f, real->t)) * span;
        // A slot scheduled before the frame was ready is presented when it is ready (target-FPS mode with
        // extrapolation put the t = 1 slot up to one step before the arrival: -2.6 ms in The Last of Us).
        lastLatency_ = std::max(real->time, ready) - arrival + contentAge;
    }
    hasPrev_ = true;
}

void FramePacer::onRealFrame(double arrival, double processing, std::vector<double>& presentTimes,
                             int framesSincePrev) {
    std::vector<PresentSlot> slots;
    onRealFrame(arrival, processing, slots, framesSincePrev);
    presentTimes.clear();
    for (const auto& s : slots) presentTimes.push_back(s.time);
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

std::vector<double> displayedTimes(const std::vector<double>& presentTimes, double period, double vblankTime,
                                   double margin) {
    std::vector<double> shown;
    if (period <= 0) return presentTimes;
    for (double p : presentTimes) {
        const double vb = vblankTime + std::ceil((p + margin - vblankTime) / period - 1e-9) * period;
        // A later present that makes the same refresh replaces the earlier frame (only the newest shows).
        if (!shown.empty() && vb <= shown.back() + 1e-6) {
            shown.back() = std::max(shown.back(), vb);
            continue;
        }
        shown.push_back(vb);
    }
    return shown;
}

}  // namespace gfg

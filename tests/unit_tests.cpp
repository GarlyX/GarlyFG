#if defined(GARLYFG_HAS_D3D11)
#include "d3d11/d3d11_interpolator.hpp"
#if defined(GARLYFG_HAS_D3D11)
#include "d3d11/game3d_gpu.hpp"
#include "game3d.hpp"
#include "garlyfg/metrics.hpp"
#include "garlyfg/synthetic_scene.hpp"
#endif
#endif
#include "test_framework.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <fstream>
#include <initializer_list>
#include <string>
#include <vector>

#include "app.hpp"
#include "cpu/cpu_math.hpp"
#include "session_log.hpp"
#include "garlyfg/frame_pacer.hpp"
#include "garlyfg/metrics.hpp"

using namespace gfg;
using namespace gfg::app;

namespace {

CliOptions parseOk(std::initializer_list<const char*> args) {
    std::vector<std::string> storage{"garlyfg"};
    storage.insert(storage.end(), args.begin(), args.end());
    std::vector<char*> argv;
    for (auto& s : storage) argv.push_back(s.data());
    CliOptions o;
    std::string err;
    GFG_CHECK(parseCli(static_cast<int>(argv.size()), argv.data(), o, err));
    GFG_CHECK(err.empty());
    return o;
}

bool parseFails(std::initializer_list<const char*> args) {
    std::vector<std::string> storage{"garlyfg"};
    storage.insert(storage.end(), args.begin(), args.end());
    std::vector<char*> argv;
    for (auto& s : storage) argv.push_back(s.data());
    CliOptions o;
    std::string err;
    const bool ok = parseCli(static_cast<int>(argv.size()), argv.data(), o, err);
    GFG_CHECK(!ok);
    GFG_CHECK(!err.empty());
    return ok;
}

std::vector<Option> makeOptions() {
    std::vector<Option> options(kOptCount);
    for (int i = 0; i < kOptCount; ++i) {
        options[i].label = kOptKeys[i];
        options[i].values = {"0", "1", "2", "3", "4"};
        options[i].index = i % 5;
    }
    return options;
}

std::filesystem::path profileTestDir() {
    const auto dir = std::filesystem::current_path() / "fg_unit_profile_test";
    std::filesystem::create_directories(dir);
    return dir;
}

}  // namespace

GFG_TEST("pacer: fixed multiplier") {
    FramePacer p(3);
    GFG_CHECK(!p.adaptive());
    GFG_CHECK(!p.extrapolate());
    GFG_CHECK_NEAR(p.effectiveRatio(), 3.0, 1e-9);
}

GFG_TEST("pacer: reset clamps multiplier") {
    FramePacer p(4);
    p.reset(0);
    GFG_CHECK_NEAR(p.effectiveRatio(), 1.0, 1e-9);
}

GFG_TEST("pacer: first fixed slots") {
    FramePacer p(4);
    std::vector<PresentSlot> s;
    p.onRealFrame(1.0, 0.002, s);
    GFG_CHECK(s.size() == 4);
    for (size_t i = 0; i < s.size(); ++i) {
        GFG_CHECK_NEAR(s[i].time, 1.002 + i * (1.0 / 60.0) / 4.0, 1e-9);
        GFG_CHECK_NEAR(s[i].t, (i + 1) / 4.0, 1e-6);
    }
}

GFG_TEST("pacer: second frame adopts interval") {
    FramePacer p(2, 0.0);
    std::vector<PresentSlot> s;
    p.onRealFrame(1.0, 0.0, s);
    p.onRealFrame(1.05, 0.0, s);
    GFG_CHECK_NEAR(p.estimatedInterval(), 0.05, 1e-9);
    GFG_CHECK(s.size() == 2);
    GFG_CHECK_NEAR(s[0].time, 1.05, 1e-9);
    GFG_CHECK_NEAR(s[1].time, 1.075, 1e-9);
}

GFG_TEST("pacer: fixed times increase") {
    FramePacer p(4, 0.0);
    std::vector<PresentSlot> s;
    double last = 0.0;
    for (int n = 0; n < 10; ++n) {
        p.onRealFrame(1.0 + n / 60.0, 0.001, s);
        for (const auto& slot : s) {
            GFG_CHECK(slot.time > last);
            last = slot.time;
        }
    }
}

GFG_TEST("pacer: skipped source frames") {
    FramePacer p(2);
    std::vector<PresentSlot> s;
    p.onRealFrame(1.0, 0.0, s);
    p.onRealFrame(1.2, 0.0, s, 4);
    GFG_CHECK_NEAR(p.estimatedInterval(), 0.05, 1e-9);
}

GFG_TEST("pacer: latency bias lowers queue") {
    FramePacer smooth(2, 0.0), low(2, 1.0);
    std::vector<PresentSlot> s;
    smooth.onRealFrame(1.0, 0.0, s);
    low.onRealFrame(1.0, 0.0, s);
    // Arriving before the previous cadence ends creates a queue; bias 1 drains it immediately.
    smooth.onRealFrame(1.01, 0.0, s);
    low.onRealFrame(1.01, 0.0, s);
    GFG_CHECK(low.queueLatency() < smooth.queueLatency());
}

GFG_TEST("pacer: reset clears display drops") {
    FramePacer p(4);
    p.setDisplay(0.01, 1.0, true, 0.001);
    std::vector<PresentSlot> s;
    p.onRealFrame(1.0, 0.0, s);
    GFG_CHECK(p.droppedByDisplay() > 0);
    p.reset(4);
    GFG_CHECK(p.droppedByDisplay() == 0);
}

GFG_TEST("pacer: target getters") {
    FramePacer p(2);
    p.setTarget(120.0, 5.0);
    GFG_CHECK(p.adaptive());
    GFG_CHECK_NEAR(p.targetFps(), 120.0, 1e-9);
}

GFG_TEST("pacer: target cadence") {
    FramePacer p(4, 0.0);
    p.setTarget(200.0);
    std::vector<PresentSlot> s;
    std::vector<double> times;
    for (int n = 0; n < 20; ++n) {
        p.onRealFrame(1.0 + n / 47.0, 0.0, s);
        // The first two frames intentionally establish the processed-frame interval.
        if (n >= 2) for (const auto& slot : s) times.push_back(slot.time);
    }
    GFG_CHECK(times.size() > 60);
    for (size_t i = 1; i < times.size(); ++i) GFG_CHECK_NEAR(times[i] - times[i - 1], 0.005, 1e-7);
}

GFG_TEST("pacer: target effective ratio") {
    FramePacer p(4);
    p.setTarget(200.0);
    std::vector<PresentSlot> s;
    p.onRealFrame(1.0, 0.0, s);
    p.onRealFrame(1.0 + 1.0 / 47.0, 0.0, s);
    GFG_CHECK_NEAR(p.effectiveRatio(), 200.0 / 47.0, 1e-9);
}

GFG_TEST("pacer: target ratio cap") {
    FramePacer p(4);
    p.setTarget(1000.0, 2.0);
    std::vector<PresentSlot> s;
    p.onRealFrame(1.0, 0.0, s);
    p.onRealFrame(1.02, 0.0, s);
    GFG_CHECK_NEAR(p.effectiveRatio(), 2.0, 1e-9);
    GFG_CHECK(s.size() == 2);
}

GFG_TEST("pacer: disable target") {
    FramePacer p(3);
    p.setTarget(200.0);
    p.setTarget(0.0);
    GFG_CHECK(!p.adaptive());
    GFG_CHECK_NEAR(p.effectiveRatio(), 3.0, 1e-9);
}

GFG_TEST("pacer: extrapolate flag") {
    FramePacer p(2);
    p.setExtrapolate(true);
    GFG_CHECK(p.extrapolate());
    p.setExtrapolate(false);
    GFG_CHECK(!p.extrapolate());
}

GFG_TEST("pacer: extrapolate slots") {
    FramePacer p(4);
    p.setExtrapolate(true);
    std::vector<PresentSlot> s;
    p.onRealFrame(1.0, 0.001, s);
    GFG_CHECK(s.size() == 4);
    for (size_t i = 0; i < s.size(); ++i) GFG_CHECK_NEAR(s[i].t, 1.0 + i / 4.0, 1e-6);
}

GFG_TEST("pacer: target mode latency is never negative") {
    // 60 FPS source, 75 FPS target (window moved to a 75 Hz monitor): the last slot is often not t = 1 and
    // can be scheduled before the arrival; the reported latency must still be the content's age, >= 0.
    FramePacer p(2);
    p.setTarget(75.0, 8.0);
    std::vector<PresentSlot> s;
    for (int i = 0; i < 120; ++i) {
        p.onRealFrame(1.0 + i / 60.0, 0.001, s);
        GFG_CHECK(p.queueLatency() >= 0.0);
        GFG_CHECK(p.queueLatency() < 2.0 / 60.0);
    }
}

GFG_TEST("pacer: target mode with extrapolation latency is never negative") {
    // "Ekrana uyarla" + "Ultra (tahmin)": the slot showing t = 1 can be scheduled before the arrival.
    FramePacer p(2);
    p.setExtrapolate(true);
    p.setTarget(200.0, 8.0);
    std::vector<PresentSlot> s;
    for (int i = 0; i < 120; ++i) {
        p.onRealFrame(1.0 + i / 33.0, 0.002, s);
        GFG_CHECK(p.queueLatency() >= 0.0);
    }
}

GFG_TEST("pacer: extrapolate lowers real latency") {
    FramePacer interpolation(2), extrapolation(2);
    extrapolation.setExtrapolate(true);
    std::vector<PresentSlot> s;
    interpolation.onRealFrame(1.0, 0.002, s);
    extrapolation.onRealFrame(1.0, 0.002, s);
    GFG_CHECK_NEAR(extrapolation.queueLatency(), 0.002, 1e-9);
    GFG_CHECK(interpolation.queueLatency() - extrapolation.queueLatency() > 0.008);
}

GFG_TEST("pacer: extrapolation shows an early real frame at once") {
    FramePacer p(3);
    p.setExtrapolate(true);
    std::vector<PresentSlot> s;
    double t = 1.0;
    for (int i = 0; i < 60; ++i) {
        t += (i % 2) ? 0.040 : 0.020;  // uneven 33 FPS game
        p.onRealFrame(t, 0.001, s);
        GFG_CHECK_NEAR(s.front().time, t + 0.001, 1e-9);
        GFG_CHECK_NEAR(p.queueLatency(), 0.001, 1e-9);
    }
}

GFG_TEST("pacer: switching to interpolation shows the next real frame alone") {
    FramePacer p(3);
    std::vector<PresentSlot> s;
    p.onRealFrame(1.0, 0.001, s);
    p.onRealFrame(1.033, 0.001, s);
    GFG_CHECK(s.size() == 3);
    p.skipGeneratedOnce();
    p.onRealFrame(1.066, 0.001, s);
    GFG_CHECK(s.size() == 1);
    GFG_CHECK_NEAR(s.front().t, 1.0, 1e-6);
    p.onRealFrame(1.1, 0.001, s);
    GFG_CHECK(s.size() == 3);  // only once
}

GFG_TEST("pacer: invalid display period") {
    FramePacer p(2);
    p.setDisplay(0.0, 1.0, true);
    GFG_CHECK_NEAR(p.displayPeriod(), 0.0, 1e-9);
    std::vector<PresentSlot> s;
    p.onRealFrame(1.0, 0.0, s);
    GFG_CHECK(s.size() == 2);
}

GFG_TEST("pacer: display snapping drops collisions") {
    FramePacer p(4);
    p.setDisplay(0.01, 1.0, true, 0.001);
    std::vector<PresentSlot> s;
    p.onRealFrame(1.0, 0.0, s);
    GFG_CHECK(s.size() == 2);
    GFG_CHECK_NEAR(s.back().t, 1.0, 1e-6);
    GFG_CHECK(p.droppedByDisplay() == 2);
}

namespace {

// Closed-loop model of the live session: a game presents at sourceFps, a capture pool of two buffers keeps the next
// two frames after the last one taken (newer ones are dropped while it is full, like Windows.Graphics.Capture), the
// consumer takes the newest, schedules it with the pacer and spends `cost(i)` seconds in each Present.
struct LoopResult {
    double processedFps = 0, outputFps = 0, maxRatio = 0, maxLatencyAfter = 0;
    int singleSlotFramesAfter = 0, framesAfter = 0;
};

LoopResult simulateLoop(FramePacer& p, double sourceFps, double seconds, double settleAfter, bool feedCost,
                        bool freshOnStale, const std::function<double(int)>& cost) {
    LoopResult r;
    double t = 0.0, costEma = 0.0;
    int lastK = -1, outputs = 0, processed = 0, presents = 0;
    std::vector<PresentSlot> slots;
    while (t < seconds) {
        const int newest = static_cast<int>(std::floor(t * sourceFps + 1e-9));
        int k = lastK < 0 ? newest : std::min(newest, lastK + 2);  // the pool stopped after two frames
        if (k <= lastK) {
            k = lastK + 1;
            t = k / sourceFps;  // wait for the next frame
        }
        if (freshOnStale && p.isStale(k / sourceFps, t)) {
            k = static_cast<int>(std::floor(t * sourceFps + 1e-9)) + 1;  // hold it, take the next one the pool gets
            t = k / sourceFps;
        }
        const int since = lastK < 0 ? 1 : std::min(k - lastK, 2);  // the pool counts what it kept, not what it dropped
        lastK = k;
        const double arrival = k / sourceFps;
        t += 0.0005;  // hand-off to the GPU
        p.onRealFrame(arrival, t - arrival, slots, since);
        ++processed;
        if (arrival > settleAfter) {
            r.maxRatio = std::max(r.maxRatio, p.effectiveRatio());
            r.maxLatencyAfter = std::max(r.maxLatencyAfter, p.queueLatency());
            ++r.framesAfter;
            if (slots.size() == 1) ++r.singleSlotFramesAfter;
        }
        double work = 0.0;
        for (const PresentSlot& s : slots) {
            t = std::max(t, s.time);
            const double c = cost(presents++);
            t += c;
            work += c;
            ++outputs;
        }
        if (feedCost && !slots.empty()) {
            const double per = work / static_cast<double>(slots.size());
            costEma = costEma == 0.0 ? per : costEma + (per - costEma) * 0.2;
            p.setPresentCost(costEma);
        }
    }
    r.processedFps = processed / seconds;
    r.outputFps = outputs / seconds;
    return r;
}

}  // namespace

GFG_TEST("pacer: adaptive ratio does not climb when presents are slow") {
    // The Last of Us Part I: 60 FPS game, 200 Hz, the GPU full so every Present took 4-14 ms. The ratio used to follow
    // the consumer's slowing pace up to 8x: 4 real FPS, ~1 s latency. It must stay at the source ratio or below.
    for (const double costMs : {2.0, 5.0, 8.0, 14.0}) {
        FramePacer p(8, 0.5);
        p.setTarget(200.0, 8.0);
        const LoopResult r = simulateLoop(p, 60.0, 10.0, 2.0, true, true, [&](int) { return costMs / 1000.0; });
        GFG_CHECK(r.maxRatio <= 200.0 / 60.0 + 0.5);
        GFG_CHECK(r.processedFps > 0.85 * 60.0);              // the game's frames are not skipped
        GFG_CHECK(r.maxLatencyAfter < 2.0 / 60.0 + 0.010);
        GFG_CHECK(r.outputFps > 60.0 * 1.2 || costMs >= 14.0);  // frames are still added where there is time
    }
}

GFG_TEST("pacer: adaptive ratio without a cost estimate converges") {
    // Even before the first cost estimate the ratio comes from the source interval, not the consumer's pace.
    FramePacer p(8, 0.5);
    p.setTarget(200.0, 8.0);
    const LoopResult r = simulateLoop(p, 60.0, 10.0, 2.0, false, true, [](int) { return 0.008; });
    GFG_CHECK(r.maxRatio <= 200.0 / 60.0 + 0.5);
    GFG_CHECK(r.processedFps > 25.0);
}

GFG_TEST("pacer: slow first presents leave no queue behind") {
    // Start-up: the first presents take 400 ms (overlay / DWM warming up while the game fills the GPU). From 3 s on no
    // frame may be later than 2 frame intervals + 10 ms, and every frame gets its generated frame (no 1x seconds).
    FramePacer p(2, 0.5);
    const LoopResult r = simulateLoop(p, 60.0, 8.0, 3.0, false, true, [](int i) { return i < 6 ? 0.4 : 0.001; });
    GFG_CHECK(r.framesAfter > 250);
    GFG_CHECK(r.maxLatencyAfter < 2.0 / 60.0 + 0.010);
    GFG_CHECK(r.singleSlotFramesAfter == 0);
    GFG_CHECK_NEAR(p.estimatedInterval(), 1.0 / 60.0, 0.002);
}

GFG_TEST("pacer: a hitch shows the next real frame alone and keeps the interval") {
    FramePacer p(3, 0.5);
    std::vector<PresentSlot> s;
    for (int i = 0; i < 60; ++i) p.onRealFrame(1.0 + i / 60.0, 0.001, s);
    const double before = p.estimatedInterval();
    p.onRealFrame(1.0 + 59 / 60.0 + 0.3, 0.001, s);  // the game stalled for 300 ms
    GFG_CHECK(s.size() == 1);
    GFG_CHECK_NEAR(s[0].t, 1.0, 1e-6);
    GFG_CHECK(p.queueLatency() < 0.002);
    GFG_CHECK_NEAR(p.estimatedInterval(), before, 1e-9);
    GFG_CHECK(p.resyncs() == 1);
    p.onRealFrame(1.0 + 59 / 60.0 + 0.3 + 1 / 60.0, 0.001, s);
    GFG_CHECK(s.size() == 3);
}

GFG_TEST("pacer: three long gaps in a row adopt the slower source") {
    FramePacer p(2, 0.5);
    std::vector<PresentSlot> s;
    double t = 1.0;
    for (int i = 0; i < 30; ++i, t += 1 / 60.0) p.onRealFrame(t, 0.001, s);
    for (int i = 0; i < 10; ++i, t += 0.1) p.onRealFrame(t, 0.001, s);  // the game now runs at 10 FPS
    GFG_CHECK(p.estimatedInterval() > 0.08);
    GFG_CHECK(s.size() == 2);
}

GFG_TEST("pacer: stale capture detection") {
    FramePacer p(2);
    std::vector<PresentSlot> s;
    GFG_CHECK(!p.isStale(0.0, 10.0));  // nothing known yet
    for (int i = 0; i < 10; ++i) p.onRealFrame(1.0 + i / 60.0, 0.001, s);
    GFG_CHECK(!p.isStale(1.2, 1.2 + 0.02));
    GFG_CHECK(p.isStale(1.2, 1.2 + 0.1));
}

GFG_TEST("display: invalid period is identity") {
    const std::vector<double> input{1.0, 1.1, 1.2};
    GFG_CHECK(displayedTimes(input, 0.0, 0.0) == input);
}

GFG_TEST("display: empty input") {
    GFG_CHECK(displayedTimes({}, 0.01, 0.0).empty());
}

GFG_TEST("display: exact refresh boundary") {
    const auto out = displayedTimes({0.009}, 0.01, 0.0, 0.001);
    GFG_CHECK(out.size() == 1);
    GFG_CHECK_NEAR(out[0], 0.01, 1e-9);
}

GFG_TEST("display: later frame replaces same refresh") {
    const auto out = displayedTimes({0.001, 0.002, 0.009}, 0.01, 0.0, 0.001);
    GFG_CHECK(out.size() == 1);
    GFG_CHECK_NEAR(out[0], 0.01, 1e-9);
}

GFG_TEST("stats: short sequence") {
    const auto s = computePacingStats({1.0, 1.01});
    GFG_CHECK(s.frames == 2);
    GFG_CHECK_NEAR(s.meanMs, 0.0, 1e-9);
}

GFG_TEST("stats: constant cadence") {
    const auto s = computePacingStats({1.0, 1.01, 1.02, 1.03});
    GFG_CHECK_NEAR(s.meanMs, 10.0, 1e-8);
    GFG_CHECK_NEAR(s.avgFps, 100.0, 1e-6);
    GFG_CHECK_NEAR(s.stddevMs, 0.0, 1e-8);
    GFG_CHECK(s.stutters == 0);
}

GFG_TEST("stats: stutter detection") {
    const auto s = computePacingStats({1.0, 1.01, 1.02, 1.05});
    GFG_CHECK(s.stutters == 1);
    GFG_CHECK_NEAR(s.maxMs, 30.0, 1e-8);
}

GFG_TEST("half: zero") {
    GFG_CHECK_NEAR(toHalfPrecision(0.0f), 0.0f, 0.0);
}

GFG_TEST("half: negative zero") {
    GFG_CHECK(std::signbit(toHalfPrecision(-0.0f)));
}

GFG_TEST("half: one") {
    GFG_CHECK_NEAR(toHalfPrecision(1.0f), 1.0f, 0.0);
}

GFG_TEST("half: common luma values") {
    for (float v : {0.0f, 0.125f, 0.25f, 0.5f, 0.75f, 1.0f, 16.0f})
        GFG_CHECK_NEAR(toHalfPrecision(v), v, 0.0);
}

GFG_TEST("half: tie rounds to even down") {
    const float v = 1.0f + std::ldexp(1.0f, -11);
    GFG_CHECK_NEAR(toHalfPrecision(v), 1.0f, 0.0);
}

GFG_TEST("half: tie rounds to even up") {
    const float v = 1.0f + 3.0f * std::ldexp(1.0f, -11);
    GFG_CHECK_NEAR(toHalfPrecision(v), 1.0f + std::ldexp(1.0f, -9), 0.0);
}

GFG_TEST("half: negative value") {
    GFG_CHECK_NEAR(toHalfPrecision(-0.5f), -0.5f, 0.0);
}

GFG_TEST("half: smallest subnormal") {
    const float v = std::ldexp(1.0f, -24);
    GFG_CHECK_NEAR(toHalfPrecision(v), v, 0.0);
}

GFG_TEST("half: subnormal ties") {
    GFG_CHECK_NEAR(toHalfPrecision(std::ldexp(1.0f, -25)), 0.0f, 0.0);
    GFG_CHECK_NEAR(toHalfPrecision(3.0f * std::ldexp(1.0f, -25)), std::ldexp(1.0f, -23), 0.0);
}

GFG_TEST("half: tiny value becomes zero") {
    GFG_CHECK_NEAR(toHalfPrecision(std::ldexp(1.0f, -40)), 0.0f, 0.0);
}

GFG_TEST("lanczos: origin") {
    GFG_CHECK_NEAR(lanczos3(0.0f), 1.0f, 0.0);
}

GFG_TEST("lanczos: integer zeros") {
    GFG_CHECK_NEAR(lanczos3(1.0f), 0.0f, 1e-6);
    GFG_CHECK_NEAR(lanczos3(-2.0f), 0.0f, 1e-6);
}

GFG_TEST("lanczos: outside support") {
    GFG_CHECK_NEAR(lanczos3(3.0f), 0.0f, 0.0);
    GFG_CHECK_NEAR(lanczos3(-8.0f), 0.0f, 0.0);
}

GFG_TEST("lanczos: symmetry") {
    for (float x : {0.1f, 0.5f, 1.3f, 2.7f}) GFG_CHECK_NEAR(lanczos3(x), lanczos3(-x), 0.0);
}

GFG_TEST("lanczos: weight sums") {
    // Finite-support Lanczos is normalized by the sampler. These reference sums were independently
    // evaluated in double precision; the sum is deliberately not forced to one before normalization.
    const float fractions[] = {0.0f, 0.125f, 0.25f, 0.5f, 0.75f, 0.999f};
    const double expected[] = {1.0, 0.99904198, 0.99697154, 0.99429855, 0.99697154, 0.99999993};
    for (int k = 0; k < 6; ++k) {
        float sum = 0.0f;
        for (int i = 0; i < 6; ++i) sum += lanczos3(fractions[k] - static_cast<float>(i - 2));
        GFG_CHECK_NEAR(sum, expected[k], 2e-5);
    }
}

GFG_TEST("cli: defaults") {
    const auto o = parseOk({});
    GFG_CHECK(!o.anyArgs);
    GFG_CHECK(o.frames == 120);
    GFG_CHECK(o.settings.multiplier == 2);
    GFG_CHECK_NEAR(o.fps, 30.0, 1e-9);
}

GFG_TEST("cli: help text matches the parser") {
    // Every option parseCli accepts is documented, and the documented defaults are the real ones (the help used to say
    // "low (varsayılan)" for --latency while the default was auto, and left out auto / --measure-fps / --max-ratio).
    const std::string help = helpText();
    const char* options[] = {"--help", "--headless", "--diag", "--ui-test", "--frames", "--config", "--backend",
                             "--adapter", "--multiplier", "--quality", "--scene", "--fps", "--res", "--list-windows",
                             "--capture", "--measure-fps", "--seconds", "--no-counter", "--counter-pos",
                             "--counter-scale", "--counter-detail", "--latency", "--flow", "--target", "--max-ratio",
                             "--vblank", "--sync-gpu", "--capture-api", "--hdr", "--power-saver", "--neural",
                             "--fallback", "--hud-protect", "--hud", "--always-show"};
    for (const char* opt : options) {
        GFG_CHECK(help.find(opt) != std::string::npos);
        // and the parser knows it (a missing value is fine here; only "unknown argument" is a failure)
        std::vector<std::string> storage{"garlyfg", opt};
        std::vector<char*> argv;
        for (auto& s : storage) argv.push_back(s.data());
        CliOptions o;
        std::string err;
        parseCli(static_cast<int>(argv.size()), argv.data(), o, err);
        GFG_CHECK(err.find("bilinmeyen") == std::string::npos);
    }
    const CliOptions defaults = parseOk({});
#if defined(GARLYFG_HAS_LIVE)
    GFG_CHECK(defaults.latency == LatencyMode::Auto);
#endif
    GFG_CHECK(help.find("auto (varsayılan) | low") != std::string::npos);
    GFG_CHECK(help.find("low (varsayılan)") == std::string::npos);
    GFG_CHECK_NEAR(defaults.maxRatio, 8.0, 1e-9);
    GFG_CHECK(help.find("varsayılan 8") != std::string::npos);
    GFG_CHECK(defaults.settings.multiplier == 2);
    GFG_CHECK(help.find("2 (varsayılan)") != std::string::npos);
    GFG_CHECK(help.find("yalnız pencereli arayüz") != std::string::npos);  // shortcuts are not a CLI feature
}

GFG_TEST("hotkeys: parse, name and settings round trip") {
    unsigned mods = 0, vk = 0;
    GFG_CHECK(parseHotkey("Ctrl+Alt+M", mods, vk));
    GFG_CHECK(mods == 3 && vk == 'M');
    GFG_CHECK(hotkeyName(mods, vk) == "Ctrl+Alt+M");
    GFG_CHECK(parseHotkey("alt+shift+f10", mods, vk));
    GFG_CHECK(hotkeyName(mods, vk) == "Alt+Shift+F10");
    GFG_CHECK(!parseHotkey("G", mods, vk));            // no modifier: would fire while typing
    GFG_CHECK(!parseHotkey("Ctrl+Alt+F13", mods, vk));
    GFG_CHECK(!parseHotkey("Win+G", mods, vk));
    for (size_t i = 1; i < hotkeyChoices().size(); ++i) {
        GFG_CHECK(parseHotkey(hotkeyChoices()[i], mods, vk));
        GFG_CHECK(hotkeyName(mods, vk) == hotkeyChoices()[i]);
        GFG_CHECK(hotkeyChoiceIndex(hotkeyChoices()[i]) == static_cast<int>(i));
    }
    AppSettings a;
    a.hotkeys[1] = "Ctrl+Shift+M";
    a.hotkeys[2].clear();  // off
    const auto path = (profileTestDir() / "hotkeys.ini").string();
    GFG_CHECK(writeSettingsState(path, a, false));
    AppSettings b;
    GFG_CHECK(readSettingsState(path, b));
    GFG_CHECK(b.hotkeys[0] == "Ctrl+Alt+G");
    GFG_CHECK(b.hotkeys[1] == "Ctrl+Shift+M");
    GFG_CHECK(b.hotkeys[2].empty());
}

GFG_TEST("metrics: border PSNR looks only at the outer strip") {
    ImageRGBA8 a(64, 64), b(64, 64);
    std::fill(a.pixels.begin(), a.pixels.end(), static_cast<uint8_t>(100));
    b = a;
    for (int y = 20; y < 44; ++y)
        for (int x = 20; x < 44; ++x) b.pixels[(static_cast<size_t>(y) * 64 + x) * 4] = 0;  // interior differs
    GFG_CHECK(borderPsnr(a, b, 8) >= 99.0);
    b.pixels[0] = 0;  // corner differs
    GFG_CHECK(borderPsnr(a, b, 8) < 60.0);
}

GFG_TEST("cli: help and headless") {
    const auto o = parseOk({"--help", "--headless", "--ui-test"});
    GFG_CHECK(o.help && o.headless && o.uiTest);
}

GFG_TEST("cli: multiplier and clamp") {
    GFG_CHECK(parseOk({"-m", "3"}).settings.multiplier == 3);
    GFG_CHECK(parseOk({"--multiplier", "99"}).settings.multiplier == 4);
}

GFG_TEST("cli: automatic multiplier") {
    const auto o = parseOk({"-m", "auto"});
    GFG_CHECK_NEAR(o.targetFps, -1.0, 1e-9);
    GFG_CHECK(o.settings.multiplier == 4);
}

GFG_TEST("cli: refresh target") {
    const auto o = parseOk({"--target", "refresh"});
    GFG_CHECK_NEAR(o.targetFps, -1.0, 1e-9);
}

GFG_TEST("cli: numeric target") {
    const auto o = parseOk({"--target", "144.5"});
    GFG_CHECK_NEAR(o.targetFps, 144.5, 1e-9);
}

GFG_TEST("cli: backend quality scene") {
    const auto o = parseOk({"--backend", "cpu", "--quality", "quality", "--scene", "fast"});
    GFG_CHECK(o.settings.backend == BackendType::CPU);
    GFG_CHECK(o.settings.quality == QualityPreset::Quality);
    GFG_CHECK(o.scene == SceneType::Fast);
}

GFG_TEST("cli: flow values") {
    GFG_CHECK(parseOk({"--flow", "auto"}).settings.flowLevel == -1);
    GFG_CHECK(parseOk({"--flow", "100"}).settings.flowLevel == 0);
    GFG_CHECK(parseOk({"--flow", "50"}).settings.flowLevel == 1);
    GFG_CHECK(parseOk({"--flow", "25"}).settings.flowLevel == 2);
    GFG_CHECK(parseOk({"--flow", "12.5"}).settings.flowLevel == 3);
}

GFG_TEST("cli: warp adapter") {
    GFG_CHECK(parseOk({"--adapter", "warp"}).settings.adapterIndex == kAdapterWarp);
}

GFG_TEST("cli: resolution") {
    const auto o = parseOk({"--res", "1920x1080"});
    GFG_CHECK(o.width == 1920 && o.height == 1080);
}

GFG_TEST("cli: HUD rectangle") {
    const auto o = parseOk({"--hud", "80,75,18,22"});
    GFG_CHECK(o.settings.hudRectCount == 1);
    GFG_CHECK_NEAR(o.settings.hudRects[0].x0, 0.8f, 1e-6);
    GFG_CHECK_NEAR(o.settings.hudRects[0].y1, 0.97f, 1e-6);
}

GFG_TEST("cli: HUD rectangle limit") {
    parseFails({"--hud", "1,1,2,2", "--hud", "1,1,2,2", "--hud", "1,1,2,2", "--hud", "1,1,2,2",
                "--hud", "1,1,2,2"});
}

GFG_TEST("cli: invalid resolution") {
    parseFails({"--res", "bozuk"});
}

GFG_TEST("cli: unknown argument") {
    parseFails({"--bilinmeyen"});
}

GFG_TEST("cli: missing value") {
    parseFails({"--frames"});
}

#if defined(GARLYFG_HAS_LIVE)
GFG_TEST("system: VRR setting parser") {
    GFG_CHECK(parseVrrOptimize("") == -1);
    GFG_CHECK(parseVrrOptimize("SwapEffectUpgradeEnable=1;") == -1);
    GFG_CHECK(parseVrrOptimize("VRROptimizeEnable=1;") == 1);
    GFG_CHECK(parseVrrOptimize("SwapEffectUpgradeEnable=1;VRROptimizeEnable=0;") == 0);
    GFG_CHECK(parseVrrOptimize("XVRROptimizeEnable=1;") == -1);  // only whole keys
    GFG_CHECK(parseVrrOptimize("VRROptimizeEnable=") == -1);
}
#endif

GFG_TEST("cli: latency ultra") {
#if defined(GARLYFG_HAS_LIVE)
    GFG_CHECK(parseOk({"--latency", "ultra"}).latency == LatencyMode::Ultra);
#else
    parseFails({"--latency", "ultra"});
#endif
}

GFG_TEST("cli: live flags") {
    const auto o = parseOk({"--capture", "Oyun", "--always-show", "--no-counter", "--list-windows", "--sync-gpu"});
    GFG_CHECK(o.capture == "Oyun");
    GFG_CHECK(o.alwaysShow && o.noCounter && o.listWindows && o.syncGpu);
}

GFG_TEST("cli: quality feature flags") {
    const auto o = parseOk({"--hdr", "on", "--capture-api", "dxgi", "--vblank", "on", "--neural", "on",
                            "--fallback", "high", "--hud-protect", "off", "--power-saver", "on",
                            "--counter-pos", "br", "--counter-scale", "2", "--counter-detail", "on"});
    GFG_CHECK(o.hdr == 1 && o.captureApi == 2 && o.vblankLock == 1 && o.powerSaver);
    GFG_CHECK(o.counterCorner == 3 && o.counterDetail);
    GFG_CHECK_NEAR(o.counterScale, 2.0, 1e-9);
    GFG_CHECK(o.settings.neuralRefine);
    GFG_CHECK(!o.settings.hudProtection);
    GFG_CHECK_NEAR(o.settings.fallbackStrength, 1.0f, 1e-6);
}

GFG_TEST("cli: numeric options") {
    const auto o = parseOk({"--frames", "42", "--fps", "47.5", "--seconds", "9.5"});
    GFG_CHECK(o.frames == 42);
    GFG_CHECK_NEAR(o.fps, 47.5, 1e-9);
    GFG_CHECK_NEAR(o.seconds, 9.5, 1e-9);
}

GFG_TEST("settings: stable key count") {
    const auto options = makeOptions();
    GFG_CHECK(options.size() == static_cast<size_t>(kOptCount));
    GFG_CHECK(std::string(kOptKeys[0]) == "carpan");
    GFG_CHECK(std::string(kOptKeys[kOptCount - 2]) == "sayac_konum");
    GFG_CHECK(std::string(kOptKeys[kOptCount - 1]) == "hedef");
}

GFG_TEST("settings: general round trip") {
    const auto dir = profileTestDir();
    const auto path = (dir / "general.ini").string();
    auto before = makeOptions();
    GFG_CHECK(writeSettingsFile(path, before, true, false, false));
    auto after = makeOptions();
    for (auto& o : after) o.index = 0;
    bool advanced = false, autoStart = true;
    GFG_CHECK(readSettingsFile(path, after, advanced, autoStart));
    for (int i = 0; i < kOptCount; ++i) GFG_CHECK(after[i].index == before[i].index);
    GFG_CHECK(advanced);
    GFG_CHECK(autoStart);  // A general settings file has no auto-start key: preserve the caller's value.
    std::filesystem::remove_all(dir);
}

GFG_TEST("settings: profile round trip") {
    const auto dir = profileTestDir();
    const auto path = (dir / "nested" / "game.ini").string();
    auto before = makeOptions();
    GFG_CHECK(writeSettingsFile(path, before, false, true, true));
    auto after = makeOptions();
    bool advanced = true, autoStart = false;
    GFG_CHECK(readSettingsFile(path, after, advanced, autoStart));
    GFG_CHECK(advanced);  // A game profile has no UI-layout key: preserve the caller's value.
    GFG_CHECK(autoStart);
    GFG_CHECK(after[kQuality].index == before[kQuality].index);
    std::filesystem::remove_all(dir);
}

GFG_TEST("settings: missing file preserves state") {
    auto options = makeOptions();
    bool advanced = true, autoStart = true;
    GFG_CHECK(!readSettingsFile("fg_unit_missing.ini", options, advanced, autoStart));
    GFG_CHECK(advanced && autoStart);
    GFG_CHECK(options[kFlow].index == makeOptions()[kFlow].index);
}

GFG_TEST("settings: invalid values ignored") {
    const auto dir = profileTestDir();
    const auto path = dir / "invalid.ini";
    {
        std::FILE* f = std::fopen(path.string().c_str(), "w");
        GFG_CHECK(f != nullptr);
        std::fprintf(f, "carpan=99\nkalite=-1\n");
        std::fclose(f);
    }
    auto options = makeOptions();
    options[kMultiplier].index = 2;
    options[kQuality].index = 1;
    bool advanced = false, autoStart = false;
    GFG_CHECK(readSettingsFile(path.string(), options, advanced, autoStart));
    GFG_CHECK(options[kMultiplier].index == 2);
    GFG_CHECK(options[kQuality].index == 1);
    std::filesystem::remove_all(dir);
}

GFG_TEST("settings: unknown keys ignored") {
    const auto dir = profileTestDir();
    const auto path = dir / "unknown.ini";
    {
        std::FILE* f = std::fopen(path.string().c_str(), "w");
        GFG_CHECK(f != nullptr);
        std::fprintf(f, "gelecekteki_anahtar=42\ngelismis=1\n");
        std::fclose(f);
    }
    auto options = makeOptions();
    bool advanced = false, autoStart = false;
    GFG_CHECK(readSettingsFile(path.string(), options, advanced, autoStart));
    GFG_CHECK(advanced);
    GFG_CHECK(options[kFlow].index == makeOptions()[kFlow].index);
    std::filesystem::remove_all(dir);
}

GFG_TEST("settings: wrong option count rejected") {
    const auto dir = profileTestDir();
    std::vector<Option> options(1);
    bool advanced = false, autoStart = false;
    GFG_CHECK(!writeSettingsFile((dir / "wrong.ini").string(), options, false, false, false));
    GFG_CHECK(!readSettingsFile((dir / "wrong.ini").string(), options, advanced, autoStart));
    std::filesystem::remove_all(dir);
}


GFG_TEST("settings v2: FPS counter style round trip") {
    const auto dir = profileTestDir();
    const auto path = (dir / "counter.ini").string();
    CounterStyle st;
    st.corner = 2;
    st.scale = 1.5f;
    st.margin = 32;
    st.font = "Cascadia Mono";
    st.bold = false;
    st.color = 0x2BD67B;
    st.accent = 0x4DA3FF;
    st.background = 0;
    st.shadow = false;
    st.list = true;
    st.items = kCounterOutputFps | kCounterLatency | kCounterGpuTime;
    AppSettings before;
    applyCounterStyle(before, st);
    GFG_CHECK(before.counterDetail && before.counterCorner == 2);
    GFG_CHECK(writeSettingsState(path, before, false));
    AppSettings after;
    GFG_CHECK(readSettingsState(path, after));
    const CounterStyle back = counterStyleOf(after);
    GFG_CHECK(back.corner == 2 && back.margin == 32 && back.font == "Cascadia Mono" && !back.bold);
    GFG_CHECK_NEAR(back.scale, 1.5f, 1e-6);
    GFG_CHECK(back.color == 0x2BD67B && back.accent == 0x4DA3FF && back.background == 0 && !back.shadow && back.list);
    GFG_CHECK(back.items == (kCounterOutputFps | kCounterLatency | kCounterGpuTime));
    // Old files (no item list): the default items, plus latency and ratio when the detail line was on.
    AppSettings old;
    old.counterDetail = true;
    GFG_CHECK(counterStyleOf(old).items == (kCounterDefaultItems | kCounterLatency | kCounterRatio));
}

GFG_TEST("settings v2: complete engine and live round trip") {
    const auto dir = profileTestDir();
    const auto path = (dir / "state.ini").string();
    AppSettings before;
    before.engine.multiplier = 4;
    before.engine.quality = QualityPreset::Quality;
    before.engine.flowLevel = 3;
    before.engine.backend = BackendType::CPU;
    before.engine.adapterIndex = kAdapterWarp;
    before.engine.cpuThreads = 7;
    before.engine.sceneCostThreshold = 0.061f;
    before.engine.occlusionTau = 3.25f;
    before.engine.fallbackCost0 = 0.021f;
    before.engine.hudMinNeighbours = 5;
    before.engine.hudRectCount = 1;
    before.engine.hudRects[0] = {0.1f, 0.2f, 0.3f, 0.4f};
    before.engine.gpuTiming = false;
    before.engine.profileStages = true;
    before.latency = 3;
    before.counterVisible = false;
    before.captureApi = 2;
    before.powerSaver = true;
    before.counterCorner = 3;
    before.counterScale = 1.5;
    before.counterDetail = true;
    before.targetFps = 143.5;
    before.scene = SceneType::Fast;
    before.demoFps = 47.0;
    before.demoWidth = 1920;
    before.demoHeight = 1080;
    before.slowMo = 2;
    before.advanced = true;
    before.autoStart = true;
    GFG_CHECK(writeSettingsState(path, before, true));
    AppSettings after;
    GFG_CHECK(readSettingsState(path, after));
    GFG_CHECK(after.sourceVersion == 2);
    GFG_CHECK(after.engine.multiplier == 4 && after.engine.quality == QualityPreset::Quality);
    GFG_CHECK(after.engine.flowLevel == 3 && after.engine.backend == BackendType::CPU);
    GFG_CHECK(after.engine.adapterIndex == kAdapterWarp && after.engine.cpuThreads == 7);
    GFG_CHECK_NEAR(after.engine.sceneCostThreshold, before.engine.sceneCostThreshold, 1e-7);
    GFG_CHECK_NEAR(after.engine.occlusionTau, before.engine.occlusionTau, 1e-7);
    GFG_CHECK_NEAR(after.engine.fallbackCost0, before.engine.fallbackCost0, 1e-7);
    GFG_CHECK(after.engine.hudMinNeighbours == 5 && after.engine.hudRectCount == 1);
    GFG_CHECK_NEAR(after.engine.hudRects[0].x1, 0.3f, 1e-7);
    GFG_CHECK(!after.engine.gpuTiming && after.engine.profileStages);
    GFG_CHECK(after.latency == 3 && !after.counterVisible && after.captureApi == 2 && after.powerSaver);
    GFG_CHECK(after.counterCorner == 3 && after.counterDetail);
    GFG_CHECK_NEAR(after.counterScale, 1.5, 1e-9);
    GFG_CHECK_NEAR(after.targetFps, 143.5, 1e-9);
    GFG_CHECK(after.scene == SceneType::Fast && after.demoWidth == 1920 && after.demoHeight == 1080);
    GFG_CHECK_NEAR(after.demoFps, 47.0, 1e-9);
    GFG_CHECK(after.slowMo == 2 && after.advanced && after.autoStart);
    std::filesystem::remove_all(dir);
}

GFG_TEST("settings v2: unknown keys survive rewrite") {
    const auto dir = profileTestDir();
    const auto path = (dir / "future.ini").string();
    AppSettings state;
    state.unknown["gelecekteki_anahtar"] = "boşluklu değer = korunur";
    state.unknown["yeni_surum_dizisi"] = "1,2,3";
    GFG_CHECK(writeSettingsState(path, state, false));
    AppSettings loaded;
    GFG_CHECK(readSettingsState(path, loaded));
    GFG_CHECK(loaded.unknown["gelecekteki_anahtar"] == "boşluklu değer = korunur");
    loaded.engine.multiplier = 3;
    GFG_CHECK(writeSettingsState(path, loaded, false));
    AppSettings rewritten;
    GFG_CHECK(readSettingsState(path, rewritten));
    GFG_CHECK(rewritten.unknown["yeni_surum_dizisi"] == "1,2,3");
    std::filesystem::remove_all(dir);
}

GFG_TEST("settings v2: legacy file migrates all option kinds") {
    const auto dir = profileTestDir();
    const auto path = (dir / "legacy.ini").string();
    auto options = makeOptions();
    for (auto& option : options) option.index = 1;
    options[kMultiplier].index = 2;
    options[kQuality].index = 2;
    options[kFlow].index = 4;
    options[kLatency].index = 3;
    options[kCounter].index = 1;
    options[kSceneDetect].index = 1;
    options[kBackend].index = 1;
    options[kScene].index = 3;
    options[kFps].index = 4;
    options[kRes].index = 2;
    options[kSlowmo].index = 3;
    options[kHud].index = 1;
    options[kFallback].index = 2;
    options[kCaptureApi].index = 2;
    options[kNeural].index = 1;
    options[kPower].index = 1;
    GFG_CHECK(writeSettingsFile(path, options, true, true, true));
    AppSettings state;
    state.advanced = true;  // Legacy profiles have no UI-layout key; missing values preserve caller state.
    GFG_CHECK(readSettingsState(path, state));
    GFG_CHECK(state.sourceVersion == 1);
    GFG_CHECK(state.engine.multiplier == 4 && state.engine.quality == QualityPreset::Quality);
    GFG_CHECK(state.engine.flowLevel == 3 && state.engine.backend == BackendType::CPU);
    GFG_CHECK(!state.engine.sceneChangeDetection && !state.engine.hudProtection);
    GFG_CHECK(state.engine.neuralRefine && state.engine.fallbackStrength == 1.0f);
    GFG_CHECK(state.latency == 3 && !state.counterVisible && state.captureApi == 2 && state.powerSaver);
    GFG_CHECK(state.scene == SceneType::Fast && state.demoFps == 60.0);
    GFG_CHECK(state.demoWidth == 1920 && state.demoHeight == 1080 && state.slowMo == 3);
    GFG_CHECK(state.advanced && state.autoStart);
    std::filesystem::remove_all(dir);
}

GFG_TEST("settings v2: invalid values preserve prior state") {
    const auto dir = profileTestDir();
    const auto path = (dir / "invalid2.ini").string();
    {
        std::FILE* f = std::fopen(path.c_str(), "w");
        GFG_CHECK(f != nullptr);
        std::fprintf(f, "surum=2\ncarpan=99\nhedef_fps=-900\nfps=hatali\nhud=2\n");
        std::fclose(f);
    }
    AppSettings state;
    state.engine.multiplier = 3;
    state.targetFps = 120.0;
    state.demoFps = 47.0;
    state.engine.hudProtection = false;
    GFG_CHECK(readSettingsState(path, state));
    GFG_CHECK(state.engine.multiplier == 3);
    GFG_CHECK(state.targetFps == 120.0 && state.demoFps == 47.0 && !state.engine.hudProtection);
    std::filesystem::remove_all(dir);
}

GFG_TEST("settings v2: CLI loads shared schema and explicit flags win") {
    const auto dir = profileTestDir();
    const auto path = (dir / "cli.ini").string();
    AppSettings state;
    state.engine.multiplier = 4;
    state.engine.quality = QualityPreset::Performance;
    state.engine.backend = BackendType::CPU;
    state.demoFps = 47.0;
    state.targetFps = 144.0;
    state.counterVisible = false;
    GFG_CHECK(writeSettingsState(path, state, false));
    const auto cli = parseOk({"--config", path.c_str(), "--quality", "quality", "-m", "3"});
    GFG_CHECK(cli.settings.multiplier == 3 && cli.settings.quality == QualityPreset::Quality);
    GFG_CHECK(cli.settings.backend == BackendType::CPU && cli.fps == 47.0);
    GFG_CHECK(cli.targetFps == 0.0 && cli.noCounter);  // explicit fixed multiplier cancels the loaded target
    std::filesystem::remove_all(dir);
}

GFG_TEST("settings v2: missing CLI config is an error") {
    parseFails({"--config", "fg_unit_no_such_config.ini"});
}

GFG_TEST("settings v2: TUI option update updates canonical state") {
    CliOptions cli;
    auto options = makeOptions();
    for (auto& option : options) option.values = {"0", "1", "2", "3", "4"};
    for (auto& option : options) option.index = 0;
    AppSettings state = settingsFromOptions(cli, options, {});
    options[kQuality].index = 2;
    options[kCounter].index = 1;
    updateSettingFromOption(state, kQuality, options, {});
    updateSettingFromOption(state, kCounter, options, {});
    GFG_CHECK(state.engine.quality == QualityPreset::Quality);
    GFG_CHECK(!state.counterVisible);
    syncOptionsFromSettings(state, options, {});
    GFG_CHECK(options[kQuality].index == 2 && options[kCounter].index == 1);
}


GFG_TEST("settings v2: every TUI option survives save and reload") {
    const auto dir = profileTestDir();
    const auto path = (dir / "all_options.ini").string();
    CliOptions cli;
    auto options = makeOptions();
    options[kFps].values = {"24", "30", "40", "45", "60"};
    options[kRes].values = {"640x360", "1280x720", "1920x1080", "2560x1440"};
    for (auto& option : options) option.index = 0;
    AdapterInfo adapter;
    adapter.index = 3;
    const std::vector<AdapterInfo> adapters{adapter};
    AppSettings state = settingsFromOptions(cli, options, adapters);
    for (int option = 0; option < kOptCount; ++option) {
        options[option].index = 1;  // every option has at least two values
        updateSettingFromOption(state, option, options, adapters);
        syncOptionsFromSettings(state, options, adapters);
        GFG_CHECK(writeSettingsState(path, state, false));
        AppSettings loaded;
        GFG_CHECK(readSettingsState(path, loaded));
        auto restored = options;
        syncOptionsFromSettings(loaded, restored, adapters);
        for (int i = 0; i < kOptCount; ++i) GFG_CHECK(restored[i].index == options[i].index);
        GFG_CHECK(loaded.engine.adapterIndex == state.engine.adapterIndex);
        if (option >= kAdapter) GFG_CHECK(loaded.engine.adapterIndex == 3);
    }
    std::filesystem::remove_all(dir);
}


GFG_TEST("session log: p1 uses the nearest-rank slow percentile") {
    GFG_CHECK_NEAR(percentile1({100.0, 90.0, 80.0}), 80.0, 1e-9);
    std::vector<double> samples(100, 100.0);
    samples[0] = 50.0;
    samples[1] = 75.0;
    GFG_CHECK_NEAR(percentile1(samples), 50.0, 1e-9);
    GFG_CHECK_NEAR(percentile1({}), 0.0, 0.0);
    GFG_CHECK_NEAR(percentile1({-2.0, 90.0}), 90.0, 1e-9);
}

GFG_TEST("session log: local summary contains levels and measurements") {
    const auto dir = profileTestDir() / "session";
    SessionLog journal("Sentetik Oyun", "3x, dengeli", dir.string());
    journal.info("başladı");
    journal.warning("sınır");
    journal.error("örnek hata");
    SessionSummary summary;
    summary.averageCaptureFps = 60.0;
    summary.averageOutputFps = 179.0;
    summary.p1OutputFps = 171.0;
    summary.averageLatencyMs = 7.25;
    summary.realFrames = 120;
    summary.generatedFrames = 240;
    summary.recoveries = 2;
    summary.device = "Test GPU";
    const std::string path = journal.write(summary);
    GFG_CHECK(!path.empty());
    GFG_CHECK(std::filesystem::exists(path));
    std::ifstream input(path, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    GFG_CHECK(text.find("[BILGI]") != std::string::npos);
    GFG_CHECK(text.find("[UYARI]") != std::string::npos);
    GFG_CHECK(text.find("[HATA]") != std::string::npos);
    GFG_CHECK(text.find("oyun: Sentetik Oyun") != std::string::npos);
    GFG_CHECK(text.find("ayarlar: 3x, dengeli") != std::string::npos);
    GFG_CHECK(text.find("p1_cikis_fps: 171.00") != std::string::npos);
    GFG_CHECK(text.find("ortalama_gecikme_ms: 7.25") != std::string::npos);
    GFG_CHECK(text.find("kurtarmalar: 2") != std::string::npos);
    input.close();
    std::filesystem::remove_all(profileTestDir());
}

GFG_TEST("settings: target FPS choice applies to the adaptive multiplier") {
    CliOptions cli;
    auto options = makeOptions();
    for (auto& option : options) option.index = 0;
    const std::vector<AdapterInfo> adapters;
    AppSettings state = settingsFromOptions(cli, options, adapters);
    options[kTarget].index = targetChoiceIndex(120.0);
    updateSettingFromOption(state, kTarget, options, adapters);
    GFG_CHECK(state.targetFps == 0.0);  // fixed 2x: the choice is kept for later
    GFG_CHECK(state.adaptiveTarget == 120.0);
    options[kMultiplier].index = 3;  // "Ekrana uyarla"
    updateSettingFromOption(state, kMultiplier, options, adapters);
    GFG_CHECK(state.targetFps == 120.0);
    options[kTarget].index = 0;  // "Ekran Hz"
    updateSettingFromOption(state, kTarget, options, adapters);
    GFG_CHECK(state.targetFps == -1.0);
}

GFG_TEST("settings: old default latency moves to Auto once") {
    const auto dir = profileTestDir();
    const auto path = dir / "latency_migration.ini";
    {
        std::FILE* f = std::fopen(path.string().c_str(), "w");
        GFG_CHECK(f != nullptr);
        std::fprintf(f, "surum=2\ngecikme=0\n");  // written before the Auto mode existed
        std::fclose(f);
    }
    AppSettings loaded;
    GFG_CHECK(readSettingsState(path.string(), loaded));
    GFG_CHECK(loaded.latency == 4);
    loaded.latency = 0;  // the user picks "Düşük" explicitly afterwards
    GFG_CHECK(writeSettingsState(path.string(), loaded, false));
    AppSettings again;
    GFG_CHECK(readSettingsState(path.string(), again));
    GFG_CHECK(again.latency == 0);
    std::filesystem::remove_all(dir);
}

#if defined(GARLYFG_HAS_D3D11)
GFG_TEST("d3d11: shared device is created once and reused") {
    D3D11Interpolator::dropSharedDevices();
    if (!D3D11Interpolator::prewarmSharedDevice(kAdapterWarp)) return;  // no WARP on this machine
    FGSettings s;
    s.backend = BackendType::D3D11;
    s.adapterIndex = kAdapterWarp;
    D3D11Interpolator a, b, c;
    a.setSharedDevice(true);
    b.setSharedDevice(true);
    std::string err;
    GFG_CHECK(a.initialize(64, 64, s, &err));
    GFG_CHECK(b.initialize(64, 64, s, &err));
    GFG_CHECK(c.initialize(64, 64, s, &err));  // not shared: its own device
    GFG_CHECK(a.device() == b.device());
    GFG_CHECK(a.device() != c.device());
    D3D11Interpolator::dropSharedDevices();
    D3D11Interpolator d;
    d.setSharedDevice(true);
    GFG_CHECK(d.initialize(64, 64, s, &err));
    GFG_CHECK(d.device() != a.device());  // dropped: a new shared device
    D3D11Interpolator::dropSharedDevices();
}
GFG_TEST("game3d: GPU renderer matches the CPU reference") {
    Microsoft::WRL::ComPtr<ID3D11Device> dev;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> ctx;
    const D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, &fl, 1, D3D11_SDK_VERSION, &dev, nullptr, &ctx)))
        return;  // no WARP on this machine
    constexpr int w = 320, h = 180;
    for (double frame : {0.0, 9.0, 40.0}) {  // fast flick, after it, the colonnade walk
        SyntheticScene cpu(SceneType::Game3D, w, h, 11);
        cpu.setAntiAlias(1);
        ImageRGBA8 ref;
        cpu.render(frame, ref);
        Game3D scene(11);
        Game3DGpu gpu;
        std::string err;
        GFG_CHECK(gpu.init(dev.Get(), scene, &err));
        if (!err.empty()) std::printf("%s\n", err.c_str());
        D3D11_TEXTURE2D_DESC td{};
        td.Width = w;
        td.Height = h;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> tex, staging;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav;
        GFG_CHECK(SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &tex)));
        GFG_CHECK(SUCCEEDED(dev->CreateUnorderedAccessView(tex.Get(), nullptr, &uav)));
        td.Usage = D3D11_USAGE_STAGING;
        td.BindFlags = 0;
        td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        GFG_CHECK(SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &staging)));
        Game3DGpu::View v;
        v.seconds = 3.7 + frame / 30.0;  // SyntheticScene's game3d time at its default 30 FPS
        v.cam = scene.scriptedCamera(v.seconds);
        gpu.render(ctx.Get(), uav.Get(), w, h, v);
        ctx->CopyResource(staging.Get(), tex.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        GFG_CHECK(SUCCEEDED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m)));
        ImageRGBA8 out(w, h);
        for (int y = 0; y < h; ++y)
            std::memcpy(out.row(y), static_cast<const uint8_t*>(m.pData) + static_cast<size_t>(y) * m.RowPitch, w * 4);
        ctx->Unmap(staging.Get(), 0);
        const double p = psnr(ref, out);
        std::printf("    game3d GPU vs CPU, frame %.0f: %.1f dB\n", frame, p);
        GFG_CHECK(p >= 30.0);
    }
}
#endif

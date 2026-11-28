// fg_pacing - frame pacing simulator.
// Simulates a game delivering real frames with jitter / hitches and compares the
// output cadence of three presentation strategies:
//   immediate : every frame shown as soon as it is ready (no pacing)
//   fixed     : generated frames spaced by the nominal interval (no adaptation)
//   garlyfg   : gfg::FramePacer (EMA interval estimate + slot queue + latency bound)
//
//   fg_pacing [--fps 30,45,60] [--multiplier 2,3,4] [--jitter 0.10] [--spikes 0.02]
//             [--proc 3.0] [--seconds 20] [--seed 1] [--latency-bias 0.03] [--csv out.csv] [--ci]
//
// --target HZ (with --refresh): Phase 10 target-FPS mode against the best fixed multiplier, measured as
// content judder: how evenly the shown game time advances from one refresh to the next.

#include <cmath>
#include <random>

#include "tool_common.hpp"

using namespace gfg;

namespace {

bool g_extrapolate = false;  // --extrapolate: Phase 14 pacing (real frame first, predicted frames after)

struct Sim {
    std::vector<double> immediate, fixed, paced, vsync;  // vsync = paced + refresh snapping (Phase 11)
    double pacedLatencyMs = 0, vsyncLatencyMs = 0;
    int vsyncDropped = 0;
};

void monotonic(std::vector<double>& t) {
    for (size_t i = 1; i < t.size(); ++i) t[i] = std::max(t[i], t[i - 1] + 1e-5);
}

Sim simulate(double fps, int m, double jitter, double spikes, double procMs, double seconds, uint32_t seed,
             double bias, double refreshHz, double presentJitterMs) {
    Sim s;
    std::mt19937 rng(seed);
    std::normal_distribution<double> gauss(0.0, 1.0);
    std::uniform_real_distribution<double> uni(0.0, 1.0);
    const double nominal = 1.0 / fps;
    FramePacer pacer(m, bias);
    pacer.setExtrapolate(g_extrapolate);
    FramePacer vpacer(m, bias);
    if (refreshHz > 0) vpacer.setDisplay(1.0 / refreshHz, 0.0, true);
    std::vector<double> times;
    double t = 0.0;
    double latSum = 0.0, vlatSum = 0.0;
    int n = 0;
    while (t < seconds) {
        double dt = nominal * (1.0 + jitter * std::clamp(gauss(rng), -2.5, 2.5));
        if (uni(rng) < spikes) dt += nominal * 2.0;  // hitch (shader compile, streaming, ...)
        t += std::max(dt, nominal * 0.25);
        const double proc = procMs / 1000.0 * (0.8 + 0.4 * uni(rng));
        const double ready = t + proc;
        for (int k = 0; k < m; ++k) {
            s.immediate.push_back(ready + k * 0.0002);
            s.fixed.push_back(ready + k * nominal / m);
        }
        pacer.onRealFrame(t, proc, times);
        for (double p : times) s.paced.push_back(p);
        latSum += pacer.queueLatency();
        if (refreshHz > 0) {
            vpacer.onRealFrame(t, proc, times);
            for (double p : times) s.vsync.push_back(p);
            vlatSum += vpacer.queueLatency();
        }
        ++n;
    }
    monotonic(s.immediate);
    monotonic(s.fixed);
    monotonic(s.paced);
    monotonic(s.vsync);
    s.pacedLatencyMs = n ? latSum / n * 1000.0 : 0.0;
    s.vsyncLatencyMs = n ? vlatSum / n * 1000.0 : 0.0;
    s.vsyncDropped = vpacer.droppedByDisplay();
    // OS wake-up jitter of the presenting thread (Sleep + spin): every present lands a little late.
    std::uniform_real_distribution<double> wake(0.0, presentJitterMs / 1000.0);
    for (auto* v : {&s.immediate, &s.fixed, &s.paced, &s.vsync})
        for (double& p : *v) p += wake(rng);
    monotonic(s.immediate);
    monotonic(s.fixed);
    monotonic(s.paced);
    monotonic(s.vsync);
    if (refreshHz > 0) {
        // What the player sees: every strategy goes through the display (refresh quantization).
        const double period = 1.0 / refreshHz;
        s.immediate = displayedTimes(s.immediate, period, 0.0);
        s.fixed = displayedTimes(s.fixed, period, 0.0);
        s.paced = displayedTimes(s.paced, period, 0.0);
        s.vsync = displayedTimes(s.vsync, period, 0.0);
    }
    return s;
}

// --- Phase 10: content judder of fixed multiplier vs target-FPS output --------------------------------
struct Shown {
    double present;  // Present call time
    double content;  // game time the frame depicts
};

struct JudderResult {
    double outFps = 0;      // distinct frames shown per second
    double judderMs = 0;    // std of the content advance per refresh
    double repeats = 0;     // % of refreshes that repeat the previous frame
    double latencyMs = 0;
    double ratio = 0;       // output frames per real frame
};

JudderResult judder(std::vector<Shown> v, double period, double seconds) {
    JudderResult r;
    if (v.size() < 10) return r;
    for (size_t i = 1; i < v.size(); ++i) v[i].present = std::max(v[i].present, v[i - 1].present + 1e-5);
    // Refresh at which each frame becomes visible; the newest frame per refresh wins.
    std::vector<std::pair<double, double>> perRefresh;  // (vblank, content)
    for (const Shown& s : v) {
        const double vb = std::ceil((s.present + 0.0015) / period - 1e-9) * period;
        if (!perRefresh.empty() && vb <= perRefresh.back().first + 1e-9) perRefresh.back().second = s.content;
        else perRefresh.push_back({vb, s.content});
    }
    // Walk every refresh: a refresh without a new frame shows the previous one again (content advance 0).
    std::vector<double> adv;
    size_t j = 0;
    double shown = perRefresh[0].second;
    int repeats = 0;
    const double first = perRefresh.front().first + 0.5;  // skip warm-up
    for (double vb = perRefresh.front().first; vb <= perRefresh.back().first + 1e-9; vb += period) {
        double c = shown;
        bool fresh = false;
        while (j < perRefresh.size() && perRefresh[j].first <= vb + 1e-9) {
            c = perRefresh[j++].second;
            fresh = true;
        }
        if (vb > first) {
            adv.push_back((c - shown) * 1000.0);
            if (!fresh) ++repeats;
        }
        shown = c;
    }
    double sum = 0, sq = 0;
    for (double a : adv) { sum += a; sq += a * a; }
    const double mean = adv.empty() ? 0 : sum / adv.size();
    r.judderMs = adv.empty() ? 0 : std::sqrt(std::max(0.0, sq / adv.size() - mean * mean));
    r.repeats = adv.empty() ? 0 : 100.0 * repeats / adv.size();
    r.outFps = static_cast<double>(perRefresh.size()) / seconds;
    return r;
}

JudderResult simulateTarget(double fps, double targetHz, double refreshHz, int fixedM, double jitter, double procMs,
                            double seconds, uint32_t seed, double bias, double presentJitterMs) {
    std::mt19937 rng(seed);
    std::normal_distribution<double> gauss(0.0, 1.0);
    std::uniform_real_distribution<double> uni(0.0, 1.0);
    std::uniform_real_distribution<double> wake(0.0, presentJitterMs / 1000.0);
    const double nominal = 1.0 / fps;
    FramePacer pacer(std::max(1, fixedM), bias);
    if (fixedM <= 0) {
        pacer.setTarget(targetHz);
        pacer.setDisplay(1.0 / refreshHz, 0.0, false);
    }
    std::vector<PresentSlot> slots;
    std::vector<Shown> shown;
    double t = 0.0, prev = 0.0, latSum = 0.0;
    int n = 0;
    size_t generated = 0;
    while (t < seconds) {
        prev = t;
        t += std::max(nominal * (1.0 + jitter * std::clamp(gauss(rng), -2.5, 2.5)), nominal * 0.25);
        const double proc = procMs / 1000.0 * (0.8 + 0.4 * uni(rng));
        pacer.onRealFrame(t, proc, slots);
        for (const PresentSlot& s : slots) shown.push_back({s.time + wake(rng), prev + s.t * (t - prev)});
        generated += slots.size();
        latSum += pacer.queueLatency();
        ++n;
    }
    JudderResult r = judder(shown, 1.0 / refreshHz, seconds);
    r.latencyMs = n ? latSum / n * 1000.0 : 0.0;
    r.ratio = n ? static_cast<double>(generated) / n : 0.0;
    return r;
}

int runTargetMode(const tools::Args& args, double refresh, double presentJitter) {
    const double target = args.getDouble("target", refresh);
    const auto fpsList = tools::parseIntList(args.get("fps"), {37, 47, 55, 60, 71});
    const double jitter = args.getDouble("jitter", 0.05);
    const double proc = args.getDouble("proc", 3.0);
    const double seconds = args.getDouble("seconds", 20.0);
    const uint32_t seed = static_cast<uint32_t>(args.getInt("seed", 1));
    const double bias = args.getDouble("latency-bias", 0.12);
    std::printf("Hedef FPS modu (Faz 10) | ekran %.0f Hz | hedef %.0f FPS | jitter %.0f%% | present sapması 0-%.1f ms\n"
                "İçerik titremesi = ekrandaki oyun zamanının tazeleme başına ilerleyişinin std'si (0 = kusursuz akıcı)\n\n",
                refresh, target, jitter * 100, presentJitter);
    tools::Table table({"Temel FPS", "Mod", "Kare/gerçek", "Görünen FPS", "İçerik titremesi ms", "Tekrar %", "Gecikme ms"});
    int failures = 0;
    for (int fps : fpsList) {
        // Best fixed multiplier: the largest that does not exceed the target (at least 2x).
        const int bestM = std::clamp(static_cast<int>(target / fps), 2, 4);
        for (int m : {bestM, 0}) {
            const JudderResult r = simulateTarget(fps, target, refresh, m, jitter, proc, seconds, seed, bias, presentJitter);
            table.add({std::to_string(fps), m > 0 ? "sabit " + std::to_string(m) + "x" : "hedef " + tools::f2(target, "%.0f"),
                       tools::f2(r.ratio), tools::f2(r.outFps, "%.1f"), tools::f2(r.judderMs), tools::f2(r.repeats, "%.1f"),
                       tools::f2(r.latencyMs)});
            static JudderResult fixedR;
            if (m > 0) {
                fixedR = r;
            } else {
                // Target mode must reach the refresh rate (within 5 %: present jitter makes a few frames share a refresh) and judder no more than the fixed multiplier.
                if (target <= refresh * 1.001 && r.outFps < std::min(target, fps * 8.0) * 0.95) ++failures;
                if (r.judderMs > fixedR.judderMs * 1.05 + 0.05) ++failures;
            }
        }
    }
    table.print();
    std::printf("\nSONUÇ: %s\n", failures ? "hedef FPS modu bazı senaryolarda daha kötü" : "hedef FPS modu tüm senaryolarda daha akıcı");
    return (args.has("ci") && failures) ? 1 : 0;
}

}  // namespace

int main(int argc, char** argv) {
    tools::initConsole();
    tools::Args args(argc, argv);
    if (args.has("help") || args.has("h")) {
        std::printf("fg_pacing [--fps 30,45,60] [--multiplier 2,3,4] [--jitter 0.10] [--spikes 0.02]\n"
                    "          [--proc 3.0] [--seconds 20] [--seed 1] [--latency-bias 0.03] [--refresh 200]\n"
                    "          [--csv out.csv] [--ci]\n"
                    "  --present-jitter ms: Present çağrısının işletim sistemi uyanma sapması (--refresh ile varsayılan 0.8)\n"
                    "  --refresh Hz: ekran modeli (kareler bir sonraki tazelemede görünür) + vblank kilitli strateji\n"
                    "  --target Hz: (--refresh ile) hedef FPS modu ile sabit çarpanın içerik titremesi karşılaştırması\n");
        return 0;
    }
    g_extrapolate = args.has("extrapolate");
    if (args.has("target")) {
        const double refresh = args.getDouble("refresh", 200.0);
        return runTargetMode(args, refresh, args.getDouble("present-jitter", 0.8));
    }
    const auto fpsList = tools::parseIntList(args.get("fps"), {30, 45, 60});
    const auto mults = tools::parseIntList(args.get("multiplier"), {2, 3, 4});
    const double jitter = args.getDouble("jitter", 0.10);
    const double spikes = args.getDouble("spikes", 0.02);
    const double proc = args.getDouble("proc", 3.0);
    const double seconds = args.getDouble("seconds", 20.0);
    const uint32_t seed = static_cast<uint32_t>(args.getInt("seed", 1));
    const double bias = args.getDouble("latency-bias", 0.03);
    const double refresh = args.getDouble("refresh", 0.0);
    const double presentJitter = args.getDouble("present-jitter", refresh > 0 ? 0.8 : 0.0);

    std::printf("GarlyFG pacing simülasyonu | jitter %.0f%% | takılma olasılığı %.1f%% | işlem %.1f ms | %.0f sn",
                jitter * 100, spikes * 100, proc, seconds);
    if (refresh > 0) std::printf(" | ekran %.0f Hz (ekranda görünen kareler ölçülür) | present sapması 0-%.1f ms", refresh, presentJitter);
    std::printf("\n\n");
    tools::Table table({"Temel FPS", "Çarpan", "Strateji", "Ort FPS", "%1 düşük FPS", "Std ms", "p99 ms", "Maks ms",
                        "Takılma", "Gecikme ms"});
    std::FILE* csv = args.has("csv") ? std::fopen(args.get("csv").c_str(), "w") : nullptr;
    if (csv) std::fprintf(csv, "fps,multiplier,strategy,avg_fps,low1_fps,std_ms,p99_ms,max_ms,stutters\n");
    int failures = 0;
    for (int fps : fpsList) {
        for (int m : mults) {
            const Sim s = simulate(fps, m, jitter, spikes, proc, seconds, seed, bias, refresh, presentJitter);
            const PacingStats si = computePacingStats(s.immediate);
            const PacingStats sf = computePacingStats(s.fixed);
            const PacingStats sp = computePacingStats(s.paced);
            auto add = [&](const char* name, const PacingStats& st, const std::string& lat) {
                table.add({std::to_string(fps), std::to_string(m) + "x", name, tools::f2(st.avgFps, "%.1f"),
                           tools::f2(st.onePercentLowFps, "%.1f"), tools::f2(st.stddevMs), tools::f2(st.p99Ms),
                           tools::f2(st.maxMs), std::to_string(st.stutters), lat});
                if (csv)
                    std::fprintf(csv, "%d,%d,%s,%.2f,%.2f,%.3f,%.3f,%.3f,%d\n", fps, m, name, st.avgFps,
                                 st.onePercentLowFps, st.stddevMs, st.p99Ms, st.maxMs, st.stutters);
            };
            add("anında", si, "-");
            add("sabit", sf, "-");
            add("garlyfg", sp, tools::f2(s.pacedLatencyMs));
            if (refresh > 0) {
                const PacingStats sv = computePacingStats(s.vsync);
                add("garlyfg+vblank", sv, tools::f2(s.vsyncLatencyMs) + " (" + std::to_string(s.vsyncDropped) + " atlandı)");
                // On a real display the refresh-locked pacer must be at least as smooth as the plain one.
                if (sv.stddevMs > sp.stddevMs * 1.05) ++failures;
            }
            // The pacer must produce a smoother cadence than both naive strategies.
            if (!(sp.stddevMs < si.stddevMs && sp.stddevMs <= sf.stddevMs * 1.05)) ++failures;
        }
    }
    table.print();
    if (csv) std::fclose(csv);
    std::printf("\nGecikme = gerçek karenin gelişinden ekrana çıkışına kadar geçen ortalama süre (pacer kuyrugu dahil).\n");
    std::printf("SONUÇ: %s\n", failures ? "pacer bazı senaryolarda daha pürüzsüz DEĞİL" : "pacer tüm senaryolarda en pürüzsüz");
    return (args.has("ci") && failures) ? 1 : 0;
}

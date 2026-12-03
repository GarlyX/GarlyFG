#include "gui/telemetry.hpp"

#include <algorithm>
#include <cstdio>

#include "garlyfg/settings.hpp"

namespace gfg::gui {

namespace {
constexpr size_t kMaxSamples = 3600;  // one hour at one sample per second
constexpr size_t kMaxEvents = 200;
}  // namespace

#if defined(GARLYFG_HAS_LIVE)
void Telemetry::update(double now, const LiveStats& s, const std::string& game, const std::string& mode) {
    if (!samples_.empty() && now - samples_.back().t < 1.0) return;
    if (s.captureFps <= 0 && s.outputFps <= 0) return;  // still starting: nothing measured yet
    // A settings change restarts game mode on the same game (a few seconds, longer while shaders compile): that is
    // one session with an event, not a new one - the history used to start over at every change. A different game or
    // a long pause starts a new session.
    const bool newSession = sessions_.empty() || now - sessions_.back().end > 60.0 || game != game_;
    if (newSession) {
        sessions_.push_back({now, now});
        events_.push_back({now, 0, "Oyun modu: " + game});
        lastCuts_ = s.sceneCuts;
        lastRecoveries_ = s.recoveries;
        lastFlow_ = s.flowLevel;
        realBase_ = generatedBase_ = droppedBase_ = 0;
        lastReal_ = s.realFrames;
    } else if (mode != mode_ || s.realFrames < lastReal_) {
        // The game mode session restarted (its counters start at 0 again): keep the totals running.
        if (s.realFrames < lastReal_) {
            realBase_ = realFrames_;
            generatedBase_ = generatedFrames_;
            droppedBase_ = dropped_;
            lastCuts_ = s.sceneCuts;
            lastRecoveries_ = s.recoveries;
        }
        if (mode != mode_ && !mode_.empty()) events_.push_back({now, 4, "Ayar değişti: " + mode_ + " → " + mode});
    }
    lastReal_ = s.realFrames;
    sessions_.back().end = now;
    game_ = game;
    mode_ = mode;
    TelemetrySample x;
    x.t = now;
    x.outFps = static_cast<float>(s.outputFps);
    x.realFps = static_cast<float>(s.captureFps);
    x.ratio = static_cast<float>(s.ratio);
    x.latencyMs = static_cast<float>(s.latencyMs);
    x.displayMs = static_cast<float>(s.displayLatencyMs);
    x.presentMs = static_cast<float>(s.presentMs);
    x.motionMs = static_cast<float>(s.motionMs);
    x.interpMs = static_cast<float>(s.interpMs);
    x.workMs = static_cast<float>(s.motionMs + s.interpMs * std::max(0.0, s.ratio - 1.0));
    x.budgetMs = s.captureFps > 0 ? static_cast<float>(1000.0 / s.captureFps) : 0.0f;
    x.frameMs = s.outputFps > 0 ? static_cast<float>(1000.0 / s.outputFps) : 0.0f;
    x.worstMs = static_cast<float>(s.worstIntervalMs);
    x.vramMb = static_cast<float>(s.vramMb);
    x.uneven = static_cast<float>(s.uneven);
    x.flowLevel = static_cast<float>(s.flowLevel);
    samples_.push_back(x);
    while (samples_.size() > kMaxSamples) samples_.pop_front();
    while (sessions_.size() > 1 && sessions_.front().end < samples_.front().t) sessions_.erase(sessions_.begin());
    realFrames_ = realBase_ + s.realFrames;
    generatedFrames_ = generatedBase_ + s.generatedFrames;
    dropped_ = droppedBase_ + s.droppedCaptures;
    if (s.flowLevel != lastFlow_) {
        events_.push_back({now, 1, std::string("Akış ölçeği ") + flowLevelName(lastFlow_) + " → " + flowLevelName(s.flowLevel)});
        lastFlow_ = s.flowLevel;
    }
    if (s.sceneCuts > lastCuts_) {
        events_.push_back({now, 2, "Sahne kesmesi"});
        lastCuts_ = s.sceneCuts;
    }
    if (s.recoveries > lastRecoveries_) {
        events_.push_back({now, 3, "Kurtarma: " + s.lastRecovery});
        lastRecoveries_ = s.recoveries;
    }
    while (events_.size() > kMaxEvents) events_.erase(events_.begin());
}
#endif

void Telemetry::reset() {
    samples_.clear();
    sessions_.clear();
    events_.clear();
    realFrames_ = generatedFrames_ = dropped_ = lastCuts_ = 0;
    realBase_ = generatedBase_ = droppedBase_ = lastReal_ = 0;
    lastRecoveries_ = 0;
    lastFlow_ = -1;
}

std::vector<float> Telemetry::values(Field f, double windowSec) const {
    std::vector<float> v;
    if (samples_.empty()) return v;
    const double from = windowSec > 0 ? samples_.back().t - windowSec : -1e300;
    for (const auto& s : samples_)
        if (s.t >= from) v.push_back(s.*f);
    return v;
}

Telemetry::Stat Telemetry::stat(Field f, double windowSec) const {
    Stat st;
    const std::vector<float> v = values(f, windowSec);
    if (v.empty()) return st;
    st.valid = true;
    st.cur = v.back();
    st.min = *std::min_element(v.begin(), v.end());
    st.max = *std::max_element(v.begin(), v.end());
    double sum = 0;
    for (float x : v) sum += x;
    st.avg = static_cast<float>(sum / v.size());
    return st;
}

double Telemetry::sessionSeconds() const {
    return sessions_.empty() ? 0.0 : sessions_.back().end - sessions_.back().start;
}

bool Telemetry::exportCsv(const std::string& path) const {
    std::FILE* f = std::fopen(path.c_str(), "w");
    if (!f) return false;
    std::fprintf(f, "zaman_sn;cikis_fps;gercek_fps;oran;gecikme_ms;ekrana_ms;present_ms;hareket_ms;ara_kare_ms;"
                    "is_yuku_ms;butce_ms;kare_suresi_ms;en_uzun_ms;duzensiz;akis;vram_mb\n");
    const double t0 = samples_.empty() ? 0.0 : samples_.front().t;
    for (const auto& s : samples_)
        std::fprintf(f, "%.0f;%.1f;%.1f;%.2f;%.2f;%.2f;%.2f;%.3f;%.3f;%.3f;%.2f;%.2f;%.2f;%.0f;%.0f;%.0f\n", s.t - t0,
                     s.outFps, s.realFps, s.ratio, s.latencyMs, s.displayMs, s.presentMs, s.motionMs, s.interpMs,
                     s.workMs, s.budgetMs, s.frameMs, s.worstMs, s.uneven, s.flowLevel, s.vramMb);
    return std::fclose(f) == 0;
}

}  // namespace gfg::gui

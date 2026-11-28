#include "session_log.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace gfg::app {

namespace {
std::string timestamp() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t time = std::chrono::system_clock::to_time_t(now);
    std::tm tm{};
#if defined(_WIN32)
    localtime_s(&tm, &time);
#else
    localtime_r(&time, &tm);
#endif
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
    char text[64];
    std::snprintf(text, sizeof(text), "%04d%02d%02d_%02d%02d%02d_%03d", tm.tm_year + 1900, tm.tm_mon + 1,
                  tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, static_cast<int>(ms));
    return text;
}
}  // namespace

const char* toString(LogLevel level) {
    switch (level) {
        case LogLevel::Info: return "BILGI";
        case LogLevel::Warning: return "UYARI";
        case LogLevel::Error: return "HATA";
    }
    return "BILGI";
}

double percentile1(std::vector<double> samples) {
    samples.erase(std::remove_if(samples.begin(), samples.end(), [](double v) { return !std::isfinite(v) || v < 0.0; }),
                  samples.end());
    if (samples.empty()) return 0.0;
    std::sort(samples.begin(), samples.end());
    const size_t index = static_cast<size_t>(std::ceil(samples.size() * 0.01)) - 1;
    return samples[index];
}

SessionLog::SessionLog(std::string game, std::string settings, std::string baseDirectory)
    : game_(std::move(game)), settings_(std::move(settings)) {
    if (baseDirectory.empty()) {
        const char* local = std::getenv("LOCALAPPDATA");
        baseDirectory = std::string(local ? local : ".") + "/GarlyFG";
    }
    directory_ = baseDirectory + "/oturumlar";
    path_ = directory_ + "/" + timestamp() + ".txt";
    info("Oturum başladı.");
}

void SessionLog::log(LogLevel level, const std::string& message) {
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::system_clock::now().time_since_epoch()).count();
    lines_.push_back("[" + std::to_string(ms) + "] [" + toString(level) + "] " + message);
}

std::string SessionLog::write(const SessionSummary& s) {
    std::error_code ec;
    std::filesystem::create_directories(directory_, ec);
    std::ofstream out(path_, std::ios::binary | std::ios::trunc);
    if (!out) return {};
    const char bom[] = {static_cast<char>(0xEF), static_cast<char>(0xBB), static_cast<char>(0xBF)};
    out.write(bom, 3);
    out << "GarlyFG yerel oturum özeti\noyun: " << game_ << "\nayarlar: " << settings_ << "\n"
        << std::fixed;
    out.precision(2);
    out << "ortalama_gercek_fps: " << s.averageCaptureFps << "\nortalama_cikis_fps: " << s.averageOutputFps
        << "\np1_cikis_fps: " << s.p1OutputFps << "\nortalama_gecikme_ms: " << s.averageLatencyMs
        << "\nortalama_ekran_gecikme_ms: " << s.averageDisplayLatencyMs << "\n"
        << "gercek_kare: " << s.realFrames << "\nuretilen_kare: " << s.generatedFrames
        << "\natlanan_yakalama: " << s.droppedCaptures << "\nsahne_kesmesi: " << s.sceneCuts
        << "\nkurtarmalar: " << s.recoveries << "\ncihaz: " << s.device << "\nyakalama: " << s.captureApi
        << (s.hdr ? " HDR" : " SDR") << "\n\n== Seviyeli günlük\n";
    for (const auto& line : lines_) out << line << '\n';
    out << '[' << std::chrono::duration_cast<std::chrono::milliseconds>(
                       std::chrono::system_clock::now().time_since_epoch()).count()
        << "] [BILGI] Oturum özeti yazıldı.\n";
    return out ? path_ : std::string();
}

}  // namespace gfg::app

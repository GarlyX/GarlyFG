#include "garlyfg/settings.hpp"

#include <algorithm>
#include <cctype>

namespace gfg {

namespace {
std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
}  // namespace

const char* toString(BackendType b) {
    switch (b) {
        case BackendType::Auto: return "auto";
        case BackendType::CPU: return "cpu";
        case BackendType::D3D11: return "d3d11";
    }
    return "?";
}

const char* toString(QualityPreset q) {
    switch (q) {
        case QualityPreset::Performance: return "performance";
        case QualityPreset::Balanced: return "balanced";
        case QualityPreset::Quality: return "quality";
    }
    return "?";
}

int presetFlowLevel(QualityPreset q) {
    switch (q) {
        case QualityPreset::Performance: return 2;
        case QualityPreset::Balanced: return 1;
        case QualityPreset::Quality: return 0;
    }
    return 1;
}

const char* flowLevelName(int level) {
    switch (level) {
        case 0: return "%100";
        case 1: return "%50";
        case 2: return "%25";
        case 3: return "%12.5";
        default: return "otomatik";
    }
}

bool parseBackend(const std::string& s, BackendType& out) {
    const auto v = lower(s);
    if (v == "auto") out = BackendType::Auto;
    else if (v == "cpu") out = BackendType::CPU;
    else if (v == "d3d11" || v == "gpu" || v == "dx11") out = BackendType::D3D11;
    else return false;
    return true;
}

bool parseQuality(const std::string& s, QualityPreset& out) {
    const auto v = lower(s);
    if (v == "performance" || v == "perf" || v == "p") out = QualityPreset::Performance;
    else if (v == "balanced" || v == "b") out = QualityPreset::Balanced;
    else if (v == "quality" || v == "q") out = QualityPreset::Quality;
    else return false;
    return true;
}

MotionParams resolveMotionParams(const FGSettings& s, int width, int height) {
    MotionParams p;
    p.blockSize = 8;
    // Build levels until the coarsest is ~48x32: gives a +-64..128 px search range at 720p-1080p.
    p.levels = 1;
    while (p.levels < 7 && (width >> p.levels) >= 48 && (height >> p.levels) >= 32) ++p.levels;

    switch (s.quality) {
        case QualityPreset::Performance:
            p.finestLevel = 2;
            p.refineRadius = 1;
            p.rescueRadius = 0;
            break;
        case QualityPreset::Balanced:
            p.finestLevel = 1;
            p.refineRadius = 1;
            p.rescueRadius = 8;
            break;
        case QualityPreset::Quality:
            p.finestLevel = 0;
            p.refineRadius = 2;
            p.rescueRadius = 12;
            break;
    }
    if (s.flowLevel >= 0) p.finestLevel = std::min(s.flowLevel, 3);
    p.finestLevel = std::min(p.finestLevel, p.levels - 1);
    p.light = s.quality == QualityPreset::Performance;
    p.coarseRadius = 4;
    p.lambda = 0.004f;
    return p;
}

}  // namespace gfg

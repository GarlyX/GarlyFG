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
            // Quarter-resolution flow. A small rescue search and the full candidate set: rotation at 30 FPS
            // went from 0.5 dB under blending to 1.5 dB over it (+2 to +5 dB elsewhere) for +19-27 % GPU work,
            // still 12-18 % under Balanced. The light path stays for the power saver (FGSettings::lightInterp).
            p.finestLevel = 2;
            p.refineRadius = 1;
            p.rescueRadius = 4;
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
    p.light = s.lightInterp;
    // Exhaustive radius at the coarsest level. 12 (+-192 px at 720p) was tried on 2026-12-03: +0.09 dB on a 125-degree
    // flick recording, but frames that used to count as scene cuts (nearest real frame shown) were interpolated and
    // tore into blocks where content entered the screen - kept at 4 (clean image first).
    p.coarseRadius = 4;
    p.lambda = 0.004f;
    return p;
}

}  // namespace gfg

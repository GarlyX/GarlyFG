#include "app.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>

namespace gfg::app {

// --- in-game shortcuts ---------------------------------------------------------------------------------------------
// Modifier bits are those of RegisterHotKey (MOD_ALT 1, MOD_CONTROL 2, MOD_SHIFT 4); keys are virtual-key codes:
// A-Z and 0-9 are their ASCII codes, F1-F12 0x70-0x7B.
bool parseHotkey(const std::string& text, unsigned& mods, unsigned& vk) {
    mods = 0;
    vk = 0;
    std::string rest = text;
    for (;;) {
        const size_t plus = rest.find('+');
        if (plus == std::string::npos) break;
        std::string m = rest.substr(0, plus);
        for (auto& c : m) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (m == "ctrl") mods |= 2;
        else if (m == "alt") mods |= 1;
        else if (m == "shift") mods |= 4;
        else return false;
        rest = rest.substr(plus + 1);
    }
    if (mods == 0 || rest.empty()) return false;  // a bare key would fire while typing in the game
    std::string k = rest;
    for (auto& c : k) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (k.size() == 1 && ((k[0] >= 'A' && k[0] <= 'Z') || (k[0] >= '0' && k[0] <= '9'))) {
        vk = static_cast<unsigned>(k[0]);
        return true;
    }
    if (k.size() >= 2 && k[0] == 'F') {
        const int n = std::atoi(k.c_str() + 1);
        if (n >= 1 && n <= 12 && k.size() <= 3) {
            vk = 0x70u + static_cast<unsigned>(n - 1);
            return true;
        }
    }
    return false;
}

std::string hotkeyName(unsigned mods, unsigned vk) {
    std::string s;
    if (mods & 2) s += "Ctrl+";
    if (mods & 1) s += "Alt+";
    if (mods & 4) s += "Shift+";
    if (vk >= 0x70 && vk <= 0x7B) s += "F" + std::to_string(vk - 0x70 + 1);
    else s += static_cast<char>(vk);
    return s;
}

const std::vector<std::string>& hotkeyChoices() {
    static const std::vector<std::string> v = {
        "Kapalı",       "Ctrl+Alt+G",   "Ctrl+Alt+M",   "Ctrl+Alt+H",   "Ctrl+Alt+F",  "Ctrl+Alt+J",
        "Ctrl+Alt+K",   "Ctrl+Alt+N",   "Ctrl+Alt+B",   "Ctrl+Shift+G", "Ctrl+Shift+M", "Ctrl+Shift+H",
        "Alt+Shift+G",  "Alt+Shift+M",  "Alt+Shift+H",  "Ctrl+Alt+F9",  "Ctrl+Alt+F10", "Ctrl+Alt+F11",
        "Ctrl+Alt+F12", "Alt+F9",       "Alt+F10"};
    return v;
}

int hotkeyChoiceIndex(const std::string& name) {
    if (name.empty()) return 0;
    const auto& v = hotkeyChoices();
    for (size_t i = 1; i < v.size(); ++i)
        if (v[i] == name) return static_cast<int>(i);
    return -1;  // set in the file by hand: shown as is
}

const char* const kOptKeys[kOptCount] = {"carpan", "kalite", "akis", "gecikme", "sayac", "kesme", "gpu",
                                         "backend", "sahne", "fps", "cozunurluk", "agircekim", "hud", "fallback", "yakalama", "noral", "guc", "sayac_konum", "hedef"};

namespace {

std::string trim(std::string value) {
    const auto blank = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r'; };
    value.erase(value.begin(), std::find_if_not(value.begin(), value.end(), blank));
    value.erase(std::find_if_not(value.rbegin(), value.rend(), blank).base(), value.end());
    return value;
}

bool readMap(const std::string& path, std::map<std::string, std::string>& values) {
    std::ifstream input(path);
    if (!input) return false;
    values.clear();
    std::string line;
    while (std::getline(input, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        const size_t equal = line.find('=');
        if (equal == std::string::npos) continue;
        const std::string key = trim(line.substr(0, equal));
        if (!key.empty()) values[key] = trim(line.substr(equal + 1));
    }
    return !input.bad();
}

bool integer(const std::string& text, int& value) {
    if (text.empty()) return false;
    char* end = nullptr;
    errno = 0;
    const long parsed = std::strtol(text.c_str(), &end, 10);
    if (errno || !end || *end) return false;
    value = static_cast<int>(parsed);
    return true;
}

bool number(const std::string& text, double& value) {
    if (text.empty()) return false;
    char* end = nullptr;
    errno = 0;
    const double parsed = std::strtod(text.c_str(), &end);
    if (errno || !end || *end) return false;
    value = parsed;
    return true;
}

std::string real(double value) {
    char text[64];
    std::snprintf(text, sizeof(text), "%.17g", value);
    return text;
}

std::string hexColor(unsigned rgb) {
    char text[16];
    std::snprintf(text, sizeof(text), "%06X", rgb & 0xFFFFFFu);
    return text;
}

// "RRGGBB" (optionally with a leading #).
bool parseHexColor(const std::string& text, unsigned& rgb) {
    std::string t = text;
    if (!t.empty() && t[0] == '#') t.erase(0, 1);
    if (t.size() != 6) return false;
    unsigned v = 0;
    for (char c : t) {
        v <<= 4;
        if (c >= '0' && c <= '9') v |= static_cast<unsigned>(c - '0');
        else if (c >= 'a' && c <= 'f') v |= static_cast<unsigned>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= static_cast<unsigned>(c - 'A' + 10);
        else return false;
    }
    rgb = v;
    return true;
}

const std::map<std::string, std::string>::value_type* find(const std::map<std::string, std::string>& values,
                                                            const char* key) {
    const auto it = values.find(key);
    return it == values.end() ? nullptr : &*it;
}

void readInt(const std::map<std::string, std::string>& values, const char* key, int& target, int low, int high) {
    const auto* field = find(values, key);
    int parsed = 0;
    if (field && integer(field->second, parsed) && parsed >= low && parsed <= high) target = parsed;
}

void readReal(const std::map<std::string, std::string>& values, const char* key, double& target, double low, double high) {
    const auto* field = find(values, key);
    double parsed = 0;
    if (field && number(field->second, parsed) && parsed >= low && parsed <= high) target = parsed;
}

void readFloat(const std::map<std::string, std::string>& values, const char* key, float& target, float low, float high) {
    double parsed = target;
    readReal(values, key, parsed, low, high);
    target = static_cast<float>(parsed);
}

void readBool(const std::map<std::string, std::string>& values, const char* key, bool& target) {
    int parsed = target ? 1 : 0;
    readInt(values, key, parsed, 0, 1);
    target = parsed != 0;
}

const std::set<std::string>& schemaKeys() {
    static const std::set<std::string> keys = {
        "surum", "carpan", "hedef_fps", "uyarla_hedef", "gecikme_otomatik", "kalite", "akis", "gecikme", "sayac", "kesme", "gpu", "backend",
        "sahne", "fps", "cozunurluk", "agircekim", "hud", "fallback", "yakalama", "noral", "guc", "sayac_konum", "sayac_olcek", "sayac_ayrinti", "gelismis", "otobaslat",
        "kisayol_ac", "kisayol_carpan", "kisayol_sayac", "cpu_threads", "scene_cost_threshold", "scene_fraction_threshold", "scene_hard_cost_threshold",
        "scene_hard_fraction_threshold", "occlusion_tau", "fallback_cost0", "fallback_cost1", "hud_static_tau",
        "hud_min_neighbours", "hud_ratio", "hud_rect_count", "hud_rect_0", "hud_rect_1", "hud_rect_2", "hud_rect_3",
        "gpu_timing", "profile_stages"};
    return keys;
}

void preserveUnknown(const std::map<std::string, std::string>& values, std::map<std::string, std::string>& unknown) {
    for (const auto& [key, value] : values)
        if (!schemaKeys().count(key)) unknown[key] = value;
}

}  // namespace

AppSettings settingsFromOptions(const CliOptions& cli, const std::vector<Option>& options,
                                const std::vector<AdapterInfo>& adapters) {
    AppSettings state;
    if (options.size() != kOptCount) return state;
    state.engine = cli.settings;
    state.engine.multiplier = std::min(options[kMultiplier].index + 2, kMaxMultiplier);
    state.engine.quality = static_cast<QualityPreset>(options[kQuality].index);
    state.engine.flowLevel = options[kFlow].index - 1;
    state.engine.backend = options[kBackend].index == 0 ? BackendType::Auto
                          : options[kBackend].index == 1 ? BackendType::CPU : BackendType::D3D11;
    const int adapter = options[kAdapter].index;
    state.engine.adapterIndex = adapter == 0 || adapter > static_cast<int>(adapters.size())
                                    ? kAdapterAuto : adapters[static_cast<size_t>(adapter - 1)].index;
    state.engine.sceneChangeDetection = options[kSceneDetect].index == 0;
    state.engine.hudProtection = options[kHud].index == 0;
    state.engine.neuralRefine = options[kNeural].index == 1;
    state.engine.fallbackStrength = options[kFallback].index * 0.5f;
    state.latency = options[kLatency].index;
    state.counterVisible = options[kCounter].index == 0;
    state.captureApi = options[kCaptureApi].index;
    state.powerSaver = options[kPower].index == 1;
    state.counterCorner = options[kCounterPos].index;
    state.adaptiveTarget = cli.targetFps > 0 ? cli.targetFps : kTargetChoices[std::clamp(options[kTarget].index, 0, kTargetChoiceCount - 1)];
    state.targetFps = options[kMultiplier].index == 3 ? state.adaptiveTarget : 0.0;
    state.scene = static_cast<SceneType>(options[kScene].index);
    state.demoFps = std::atof(options[kFps].values[options[kFps].index].c_str());
    std::sscanf(options[kRes].values[options[kRes].index].c_str(), "%dx%d", &state.demoWidth, &state.demoHeight);
    state.slowMo = options[kSlowmo].index;
    return state;
}

void syncOptionsFromSettings(const AppSettings& state, std::vector<Option>& options,
                             const std::vector<AdapterInfo>& adapters) {
    if (options.size() != kOptCount) return;
    options[kMultiplier].index = state.targetFps != 0.0 ? 3 : std::clamp(state.engine.multiplier - 2, 0, 2);
    options[kQuality].index = std::clamp(static_cast<int>(state.engine.quality), 0, 2);
    options[kFlow].index = std::clamp(state.engine.flowLevel + 1, 0, 4);
    options[kLatency].index = std::clamp(state.latency, 0, 4);
    options[kCounter].index = state.counterVisible ? 0 : 1;
    options[kSceneDetect].index = state.engine.sceneChangeDetection ? 0 : 1;
    options[kAdapter].index = 0;
    for (size_t i = 0; i < adapters.size(); ++i)
        if (adapters[i].index == state.engine.adapterIndex) options[kAdapter].index = static_cast<int>(i) + 1;
    options[kBackend].index = state.engine.backend == BackendType::Auto ? 0
                              : state.engine.backend == BackendType::CPU ? 1
                              : std::min<int>(2, static_cast<int>(options[kBackend].values.size()) - 1);
    options[kScene].index = std::clamp(static_cast<int>(state.scene), 0, static_cast<int>(SceneType::Count) - 1);
    for (size_t i = 0; i < options[kFps].values.size(); ++i)
        if (std::atof(options[kFps].values[i].c_str()) == state.demoFps) options[kFps].index = static_cast<int>(i);
    for (size_t i = 0; i < options[kRes].values.size(); ++i) {
        int w = 0, h = 0;
        std::sscanf(options[kRes].values[i].c_str(), "%dx%d", &w, &h);
        if (w == state.demoWidth && h == state.demoHeight) options[kRes].index = static_cast<int>(i);
    }
    options[kSlowmo].index = std::clamp(state.slowMo, 0, 3);
    options[kHud].index = state.engine.hudProtection ? 0 : 1;
    options[kFallback].index = state.engine.fallbackStrength <= 0.0f ? 0 : state.engine.fallbackStrength < 0.75f ? 1 : 2;
    options[kCaptureApi].index = std::clamp(state.captureApi, 0, 2);
    options[kNeural].index = state.engine.neuralRefine ? 1 : 0;
    options[kPower].index = state.powerSaver ? 1 : 0;
    options[kCounterPos].index = std::clamp(state.counterCorner, 0, 3);
    options[kTarget].index = targetChoiceIndex(state.targetFps > 0 ? state.targetFps : state.adaptiveTarget);
}

void updateSettingFromOption(AppSettings& state, int option, const std::vector<Option>& options,
                             const std::vector<AdapterInfo>& adapters) {
    if (option < 0 || option >= kOptCount || options.size() != kOptCount) return;
    const int index = options[option].index;
    switch (option) {
        case kMultiplier:
            state.engine.multiplier = std::min(index + 2, kMaxMultiplier);
            state.targetFps = index == 3 ? state.adaptiveTarget : 0.0;
            break;
        case kTarget:
            state.adaptiveTarget = kTargetChoices[std::clamp(index, 0, kTargetChoiceCount - 1)];
            if (state.targetFps != 0.0) state.targetFps = state.adaptiveTarget;
            break;
        case kQuality: state.engine.quality = static_cast<QualityPreset>(index); break;
        case kFlow: state.engine.flowLevel = index - 1; break;
        case kLatency: state.latency = index; break;
        case kCounter: state.counterVisible = index == 0; break;
        case kSceneDetect: state.engine.sceneChangeDetection = index == 0; break;
        case kAdapter:
            state.engine.adapterIndex = index == 0 || index > static_cast<int>(adapters.size())
                                            ? kAdapterAuto : adapters[static_cast<size_t>(index - 1)].index;
            break;
        case kBackend: state.engine.backend = index == 0 ? BackendType::Auto : index == 1 ? BackendType::CPU : BackendType::D3D11; break;
        case kScene: state.scene = static_cast<SceneType>(index); break;
        case kFps: state.demoFps = std::atof(options[option].values[index].c_str()); break;
        case kRes: std::sscanf(options[option].values[index].c_str(), "%dx%d", &state.demoWidth, &state.demoHeight); break;
        case kSlowmo: state.slowMo = index; break;
        case kHud: state.engine.hudProtection = index == 0; break;
        case kFallback: state.engine.fallbackStrength = index * 0.5f; break;
        case kCaptureApi: state.captureApi = index; break;
        case kNeural: state.engine.neuralRefine = index == 1; break;
        case kPower: state.powerSaver = index == 1; break;
        case kCounterPos: state.counterCorner = index; break;
        default: break;
    }
}

CounterStyle counterStyleOf(const AppSettings& s) {
    CounterStyle st;
    st.corner = std::clamp(s.counterCorner, 0, 3);
    st.scale = static_cast<float>(std::clamp(s.counterScale, 0.5, 3.0));
    st.margin = std::clamp(s.counterMargin, 0, 200);
    st.font = s.counterFont;
    st.bold = s.counterBold;
    st.color = s.counterColor;
    st.accent = s.counterAccent;
    st.background = std::clamp(s.counterBackground, 0, 100);
    st.shadow = s.counterShadow;
    st.list = s.counterList;
    st.items = s.counterItems >= 0 ? static_cast<unsigned>(s.counterItems)
                                   : kCounterDefaultItems | (s.counterDetail ? kCounterLatency | kCounterRatio : 0u);
    return st;
}

void applyCounterStyle(AppSettings& s, const CounterStyle& st) {
    s.counterCorner = std::clamp(st.corner, 0, 3);
    s.counterScale = std::clamp(static_cast<double>(st.scale), 0.5, 3.0);
    s.counterMargin = st.margin;
    s.counterFont = st.font;
    s.counterBold = st.bold;
    s.counterColor = st.color;
    s.counterAccent = st.accent;
    s.counterBackground = st.background;
    s.counterShadow = st.shadow;
    s.counterList = st.list;
    s.counterItems = static_cast<int>(st.items & 127u);
    s.counterDetail = (st.items & (kCounterLatency | kCounterRatio)) != 0;
}

CounterStyle counterStyleOf(const CliOptions& cli) {
    CounterStyle st = cli.counterStyle;
    st.corner = std::clamp(cli.counterCorner, 0, 3);
    st.scale = static_cast<float>(std::clamp(cli.counterScale, 0.5, 3.0));
    if (cli.counterDetail) st.items |= kCounterLatency | kCounterRatio;
    return st;
}

void applySettingsToCli(const AppSettings& state, CliOptions& cli) {
    cli.settings = state.engine;
    cli.scene = state.scene;
    cli.fps = state.demoFps;
    cli.width = state.demoWidth;
    cli.height = state.demoHeight;
    cli.targetFps = state.targetFps;
    cli.noCounter = !state.counterVisible;
    cli.captureApi = state.captureApi;
    cli.powerSaver = state.powerSaver;
    cli.counterCorner = state.counterCorner;
    cli.counterScale = state.counterScale;
    cli.counterDetail = state.counterDetail;
    cli.counterStyle = counterStyleOf(state);
#if defined(GARLYFG_HAS_LIVE)
    cli.latency = static_cast<LatencyMode>(std::clamp(state.latency, 0, 4));
#endif
}

bool writeSettingsState(const std::string& path, const AppSettings& state, bool profile) {
    std::map<std::string, std::string> old;
    if (readMap(path, old)) {
        AppSettings defaults;
        preserveUnknown(old, defaults.unknown);
        old = defaults.unknown;
    }
    for (const auto& [key, value] : state.unknown) old[key] = value;
    const FGSettings& s = state.engine;
    std::map<std::string, std::string> out = {
        {"surum", "2"}, {"carpan", std::to_string(s.multiplier)}, {"hedef_fps", real(state.targetFps)},
        {"uyarla_hedef", real(state.adaptiveTarget)},
        {"gecikme_otomatik", "1"},
        {"kalite", toString(s.quality)}, {"akis", s.flowLevel < 0 ? "auto" : std::to_string(s.flowLevel)},
        {"gecikme", std::to_string(state.latency)}, {"sayac", state.counterVisible ? "1" : "0"},
        {"kesme", s.sceneChangeDetection ? "1" : "0"}, {"gpu", std::to_string(s.adapterIndex)},
        {"backend", toString(s.backend)}, {"sahne", toString(state.scene)}, {"fps", real(state.demoFps)},
        {"cozunurluk", std::to_string(state.demoWidth) + "x" + std::to_string(state.demoHeight)},
        {"agircekim", std::to_string(state.slowMo)}, {"hud", s.hudProtection ? "1" : "0"},
        {"fallback", real(s.fallbackStrength)}, {"yakalama", std::to_string(state.captureApi)},
        {"noral", s.neuralRefine ? "1" : "0"},
        {"guc", state.powerSaver ? "1" : "0"}, {"sayac_konum", std::to_string(state.counterCorner)},
        {"sayac_olcek", real(state.counterScale)}, {"sayac_ayrinti", state.counterDetail ? "1" : "0"},
        {"sayac_font", state.counterFont}, {"sayac_kalin", state.counterBold ? "1" : "0"},
        {"sayac_renk", hexColor(state.counterColor)}, {"sayac_vurgu", hexColor(state.counterAccent)},
        {"sayac_arka", std::to_string(state.counterBackground)}, {"sayac_golge", state.counterShadow ? "1" : "0"},
        {"sayac_liste", state.counterList ? "1" : "0"}, {"sayac_ogeler", std::to_string(state.counterItems)},
        {"sayac_kenar", std::to_string(state.counterMargin)}, {"cpu_threads", std::to_string(s.cpuThreads)},
        {"scene_cost_threshold", real(s.sceneCostThreshold)}, {"scene_fraction_threshold", real(s.sceneFractionThreshold)},
        {"scene_hard_cost_threshold", real(s.sceneHardCostThreshold)},
        {"scene_hard_fraction_threshold", real(s.sceneHardFractionThreshold)}, {"occlusion_tau", real(s.occlusionTau)},
        {"fallback_cost0", real(s.fallbackCost0)}, {"fallback_cost1", real(s.fallbackCost1)},
        {"hud_static_tau", real(s.hudStaticTau)}, {"hud_min_neighbours", std::to_string(s.hudMinNeighbours)},
        {"hud_ratio", real(s.hudRatio)}, {"hud_rect_count", std::to_string(s.hudRectCount)},
        {"gpu_timing", s.gpuTiming ? "1" : "0"}, {"profile_stages", s.profileStages ? "1" : "0"}};
    for (int i = 0; i < s.hudRectCount && i < FGSettings::kMaxHudRects; ++i) {
        const auto& r = s.hudRects[i];
        out["hud_rect_" + std::to_string(i)] = real(r.x0) + "," + real(r.y0) + "," + real(r.x1) + "," + real(r.y1);
    }
    (void)profile;  // Both flags are serialized; callers may ignore the UI-layout flag in a game profile.
    out["gelismis"] = state.advanced ? "1" : "0";
    out["otobaslat"] = state.autoStart ? "1" : "0";
    out["kisayol_ac"] = state.hotkeys[0].empty() ? "yok" : state.hotkeys[0];
    out["kisayol_carpan"] = state.hotkeys[1].empty() ? "yok" : state.hotkeys[1];
    out["kisayol_sayac"] = state.hotkeys[2].empty() ? "yok" : state.hotkeys[2];
    out.insert(old.begin(), old.end());
    std::error_code ec;
    const auto parent = std::filesystem::path(path).parent_path();
    if (!parent.empty()) std::filesystem::create_directories(parent, ec);
    std::ofstream file(path, std::ios::trunc);
    if (!file) return false;
    for (const auto& [key, value] : out) file << key << '=' << value << '\n';
    return static_cast<bool>(file);
}

bool readSettingsState(const std::string& path, AppSettings& state) {
    std::map<std::string, std::string> values;
    if (!readMap(path, values)) return false;
    state.unknown.clear();
    preserveUnknown(values, state.unknown);
    int version = 1;
    readInt(values, "surum", version, 1, 2);
    state.sourceVersion = version;
    FGSettings& s = state.engine;
    if (version == 1) {
        auto oldIndex = [&](const char* key, int current, int low, int high) {
            readInt(values, key, current, low, high);
            return current;
        };
        int v = oldIndex("carpan", s.multiplier - 2, 0, 3);
        s.multiplier = v == 3 ? 4 : v + 2;
        state.targetFps = v == 3 ? -1.0 : 0.0;
        s.quality = static_cast<QualityPreset>(oldIndex("kalite", static_cast<int>(s.quality), 0, 2));
        s.flowLevel = oldIndex("akis", s.flowLevel + 1, 0, 4) - 1;
        readInt(values, "gecikme", state.latency, 0, 4);
        if (state.latency == 0) state.latency = 4;  // old default "Düşük", see the v2 reader
        state.counterVisible = oldIndex("sayac", state.counterVisible ? 0 : 1, 0, 1) == 0;
        s.sceneChangeDetection = oldIndex("kesme", s.sceneChangeDetection ? 0 : 1, 0, 1) == 0;
        v = oldIndex("gpu", s.adapterIndex < 0 ? 0 : s.adapterIndex + 1, 0, 256);
        s.adapterIndex = v == 0 ? kAdapterAuto : v - 1;
        v = oldIndex("backend", static_cast<int>(s.backend), 0, 2);
        s.backend = v == 0 ? BackendType::Auto : v == 1 ? BackendType::CPU : BackendType::D3D11;
        state.scene = static_cast<SceneType>(oldIndex("sahne", static_cast<int>(state.scene), 0,
                                                       static_cast<int>(SceneType::Count) - 1));
        const double fps[] = {24, 30, 40, 45, 60};
        int fpsIndex = 1;
        for (int i = 0; i < 5; ++i) if (fps[i] == state.demoFps) fpsIndex = i;
        state.demoFps = fps[oldIndex("fps", fpsIndex, 0, 4)];
        const int widths[] = {640, 1280, 1920, 2560}, heights[] = {360, 720, 1080, 1440};
        int resIndex = 1;
        for (int i = 0; i < 4; ++i) if (widths[i] == state.demoWidth && heights[i] == state.demoHeight) resIndex = i;
        v = oldIndex("cozunurluk", resIndex, 0, 3);
        state.demoWidth = widths[v]; state.demoHeight = heights[v];
        readInt(values, "agircekim", state.slowMo, 0, 3);
        s.hudProtection = oldIndex("hud", s.hudProtection ? 0 : 1, 0, 1) == 0;
        s.fallbackStrength = oldIndex("fallback", static_cast<int>(s.fallbackStrength * 2.0f), 0, 2) * 0.5f;
        readInt(values, "yakalama", state.captureApi, 0, 2);
        s.neuralRefine = oldIndex("noral", s.neuralRefine ? 1 : 0, 0, 1) == 1;
        state.powerSaver = oldIndex("guc", state.powerSaver ? 1 : 0, 0, 1) == 1;
        readBool(values, "gelismis", state.advanced);
        readBool(values, "otobaslat", state.autoStart);
        return true;
    }
    readInt(values, "carpan", s.multiplier, kMinMultiplier, kMaxMultiplier);
    readReal(values, "hedef_fps", state.targetFps, -1.0, 1000.0);
    readReal(values, "uyarla_hedef", state.adaptiveTarget, -1.0, 1000.0);
    if (state.targetFps > 0.0) state.adaptiveTarget = state.targetFps;
    if (const auto* v = find(values, "kalite")) parseQuality(v->second, s.quality);
    if (const auto* v = find(values, "akis")) {
        if (v->second == "auto") s.flowLevel = -1;
        else readInt(values, "akis", s.flowLevel, 0, 3);
    }
    readInt(values, "gecikme", state.latency, 0, 4);
    // One-time move to the Auto latency mode: settings written before it existed hold the old default "Düşük"
    // (0), which the user never had to choose; in GPU-heavy games it kept 30-50 ms of latency where Auto gives
    // 5-10 ms. Files written since carry gecikme_otomatik, so a later explicit "Düşük" is kept.
    if (!find(values, "gecikme_otomatik") && state.latency == 0) state.latency = 4;
    readBool(values, "sayac", state.counterVisible);
    readBool(values, "kesme", s.sceneChangeDetection);
    readInt(values, "gpu", s.adapterIndex, kAdapterWarp, 256);
    if (const auto* v = find(values, "backend")) parseBackend(v->second, s.backend);
    if (const auto* v = find(values, "sahne")) parseScene(v->second, state.scene);
    readReal(values, "fps", state.demoFps, 1.0, 1000.0);
    if (const auto* v = find(values, "cozunurluk")) std::sscanf(v->second.c_str(), "%dx%d", &state.demoWidth, &state.demoHeight);
    readInt(values, "agircekim", state.slowMo, 0, 3);
    readBool(values, "hud", s.hudProtection);
    readFloat(values, "fallback", s.fallbackStrength, 0.0f, 1.0f);
    readInt(values, "yakalama", state.captureApi, 0, 2);
    readBool(values, "noral", s.neuralRefine);
    readBool(values, "guc", state.powerSaver);
    readInt(values, "sayac_konum", state.counterCorner, 0, 3);
    readReal(values, "sayac_olcek", state.counterScale, 0.5, 3.0);
    readBool(values, "sayac_ayrinti", state.counterDetail);
    if (const auto* v = find(values, "sayac_font"); v && !v->second.empty() && v->second.size() < 64) state.counterFont = v->second;
    readBool(values, "sayac_kalin", state.counterBold);
    if (const auto* v = find(values, "sayac_renk")) parseHexColor(v->second, state.counterColor);
    if (const auto* v = find(values, "sayac_vurgu")) parseHexColor(v->second, state.counterAccent);
    readInt(values, "sayac_arka", state.counterBackground, 0, 100);
    readBool(values, "sayac_golge", state.counterShadow);
    readBool(values, "sayac_liste", state.counterList);
    readInt(values, "sayac_ogeler", state.counterItems, -1, 127);
    readInt(values, "sayac_kenar", state.counterMargin, 0, 200);
    readBool(values, "gelismis", state.advanced);
    readBool(values, "otobaslat", state.autoStart);
    {
        const char* keys[3] = {"kisayol_ac", "kisayol_carpan", "kisayol_sayac"};
        for (int i = 0; i < 3; ++i)
            if (const auto* hk = find(values, keys[i])) {
                unsigned mods = 0, vk = 0;
                if (hk->second == "yok") state.hotkeys[i].clear();
                else if (parseHotkey(hk->second, mods, vk)) state.hotkeys[i] = hotkeyName(mods, vk);
            }
    }
    int threads = static_cast<int>(s.cpuThreads); readInt(values, "cpu_threads", threads, 0, 1024); s.cpuThreads = static_cast<unsigned>(threads);
    readFloat(values, "scene_cost_threshold", s.sceneCostThreshold, 0.0f, 1.0f);
    readFloat(values, "scene_fraction_threshold", s.sceneFractionThreshold, 0.0f, 1.0f);
    readFloat(values, "scene_hard_cost_threshold", s.sceneHardCostThreshold, 0.0f, 1.0f);
    readFloat(values, "scene_hard_fraction_threshold", s.sceneHardFractionThreshold, 0.0f, 1.0f);
    readFloat(values, "occlusion_tau", s.occlusionTau, 0.0f, 100.0f);
    readFloat(values, "fallback_cost0", s.fallbackCost0, 0.0f, 1.0f);
    readFloat(values, "fallback_cost1", s.fallbackCost1, 0.0f, 1.0f);
    readFloat(values, "hud_static_tau", s.hudStaticTau, 0.0f, 1.0f);
    readInt(values, "hud_min_neighbours", s.hudMinNeighbours, 0, 9);
    readFloat(values, "hud_ratio", s.hudRatio, 0.0f, 10.0f);
    readInt(values, "hud_rect_count", s.hudRectCount, 0, FGSettings::kMaxHudRects);
    for (int i = 0; i < s.hudRectCount; ++i) {
        if (const auto* v = find(values, ("hud_rect_" + std::to_string(i)).c_str())) {
            float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
            if (std::sscanf(v->second.c_str(), "%f,%f,%f,%f", &x0, &y0, &x1, &y1) == 4)
                s.hudRects[i] = {x0, y0, x1, y1};
        }
    }
    readBool(values, "gpu_timing", s.gpuTiming);
    readBool(values, "profile_stages", s.profileStages);
    return true;
}

// Version-1 helpers remain for migration tests and external callers of the Phase 2 API.
bool writeSettingsFile(const std::string& path, const std::vector<Option>& options, bool advanced, bool autoStart,
                       bool profile) {
    if (options.size() != static_cast<size_t>(kOptCount)) return false;
    std::error_code ec;
    const auto parent = std::filesystem::path(path).parent_path();
    if (!parent.empty()) std::filesystem::create_directories(parent, ec);
    std::FILE* f = std::fopen(path.c_str(), "w");
    if (!f) return false;
    for (int i = 0; i < kOptCount; ++i) std::fprintf(f, "%s=%d\n", kOptKeys[i], options[i].index);
    if (profile) std::fprintf(f, "otobaslat=%d\n", autoStart ? 1 : 0);
    else std::fprintf(f, "gelismis=%d\n", advanced ? 1 : 0);
    return std::fclose(f) == 0;
}

bool readSettingsFile(const std::string& path, std::vector<Option>& options, bool& advanced, bool& autoStart) {
    if (options.size() != static_cast<size_t>(kOptCount)) return false;
    std::FILE* f = std::fopen(path.c_str(), "r");
    if (!f) return false;
    char line[128];
    while (std::fgets(line, sizeof(line), f)) {
        char key[64] = {};
        int value = 0;
        if (std::sscanf(line, "%63[^=]=%d", key, &value) != 2) continue;
        if (std::string(key) == "gelismis") advanced = value != 0;
        if (std::string(key) == "otobaslat") autoStart = value != 0;
        for (int i = 0; i < kOptCount; ++i)
            if (std::string(key) == kOptKeys[i] && value >= 0 && value < static_cast<int>(options[i].values.size()))
                options[i].index = value;
    }
    return std::fclose(f) == 0;
}

}  // namespace gfg::app

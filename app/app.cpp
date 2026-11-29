#include "app.hpp"
#include "texts.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <thread>

namespace gfg::app {

std::string fmt(const char* f, double v) {
    char b[64];
    std::snprintf(b, sizeof(b), f, v);
    return b;
}

// Warning texts embed live numbers; compare only the leading words so a warning is reported once.
[[maybe_unused]] std::string warningKind(const std::string& w) { return w.substr(0, 16); }

std::string formatBytes(uint64_t b) {
    if (b >= (1ull << 30)) return fmt("%.1f GB", static_cast<double>(b) / (1ull << 30));
    return fmt("%.0f MB", static_cast<double>(b) / (1ull << 20));
}

std::string settingsPath() {
    const char* appdata = std::getenv("APPDATA");
    if (!appdata) return "garlyfg_ayarlar.ini";
    return std::string(appdata) + "/GarlyFG/ayarlar.ini";
}

// Per-game profile (Phase 18): %APPDATA%/GarlyFG/profiller/<exe>.ini
std::string profilePath(const std::string& exe) {
    const std::string settings = settingsPath();
    return settings.substr(0, settings.find_last_of('/')) + "/profiller/" + exe + ".ini";
}

bool fileExists(const std::string& p) {
    std::FILE* f = std::fopen(p.c_str(), "r");
    if (!f) return false;
    std::fclose(f);
    return true;
}

#if defined(_WIN32)
void HotkeyListener::start() {
        thread_ = std::thread([this] {
            tid_ = GetCurrentThreadId();
            okToggle_ = RegisterHotKey(nullptr, 1, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'G') != 0;
            okMult_ = RegisterHotKey(nullptr, 2, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'M') != 0;
            okCounter_ = RegisterHotKey(nullptr, 3, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'H') != 0;  // counter
            ready_ = true;
            MSG msg;
            while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
                if (msg.message != WM_HOTKEY) continue;
                std::lock_guard<std::mutex> lk(mutex_);
                events_.push_back({msg.wParam == 1 ? Kind::Toggle : msg.wParam == 2 ? Kind::Multiplier : Kind::Counter,
                                   GetForegroundWindow()});
            }
            UnregisterHotKey(nullptr, 1);
            UnregisterHotKey(nullptr, 2);
            UnregisterHotKey(nullptr, 3);
        });
        while (!ready_) std::this_thread::yield();
    }

void HotkeyListener::stop() {
        if (!thread_.joinable()) return;
        PostThreadMessageW(tid_, WM_QUIT, 0, 0);
        thread_.join();
    }

bool HotkeyListener::poll(Event& e) {
        std::lock_guard<std::mutex> lk(mutex_);
        if (events_.empty()) return false;
        e = events_.front();
        events_.pop_front();
        return true;
    }

#endif

App::App(const CliOptions& cli, bool loadSaved) {
        // Software rasterizers (Microsoft Basic Render Driver / WARP) are not real GPUs: hide them.
        for (const auto& a : enumerateAdapters())
            if (!a.software) adapters_.push_back(a);
        buildOptions(cli);
#if defined(GARLYFG_HAS_LIVE)
        // First run (no settings file yet): show the setup hints (Phase 18).
        if (loadSaved && !fileExists(settingsPath())) wizard_ = true;
        if (loadSaved) hints_ = querySystemHints();
#endif
        if (loadSaved) loadSettings();
        log("GarlyFG " GARLYFG_VERSION_STRING " hazır · " + std::to_string(adapters_.size()) + txt::kEkranKarti);
#if defined(GARLYFG_HAS_LIVE)
        // Game mode's D3D11 device now, while no game fills the GPU: created later it waited seconds inside NVIDIA's
        // capture hook (see prewarmLiveDevice). In the background, so the menu opens at once.
        std::thread([adapter = currentSettings().adapterIndex] { prewarmLiveDevice(adapter); }).detach();
        hotkeys_.start();
        // Only advertise the shortcuts that could be registered: another program may own one of them (seen on a
        // test machine: Ctrl+Alt+M was taken, and pressing it opened the game's map instead).
        if (hotkeys_.toggleRegistered())
            log(std::string("Oyundayken Ctrl+Alt+G: Frame Gen aç/kapat") +
                (hotkeys_.multiplierRegistered() ? " · Ctrl+Alt+M: çarpanı değiştir" : "") +
                (hotkeys_.counterRegistered() ? " · Ctrl+Alt+H: sayaç" : "") + ". (Konsola geçmeniz gerekmez.)");
        else
            log(txt::kUyariCtrlAltG);
        if (!hotkeys_.multiplierRegistered()) log(txt::kUyariCtrlAltM);
        if (!hotkeys_.counterRegistered()) log(txt::kUyariCtrlAltH);
        log(txt::kYaDaBuradaEnter);
#else
        log(txt::kEnterIleSentetikDemoyu);
#endif
    }

App::~App() {
        demo_.stop();
#if defined(GARLYFG_HAS_LIVE)
        live_.stop();
#endif
        if (task_.joinable()) task_.join();
        if (logFile_) std::fclose(logFile_);
    }

bool App::quit() const { return quit_; }

#if defined(GARLYFG_HAS_LIVE)
void App::openPicker() {
        windows_ = listCaptureWindows();
        pickSel_ = guessGameWindow(windows_);
        picker_ = true;
        std::string msg = std::to_string(windows_.size()) + txt::kPencereBulunduSecEnter;
        if (!windows_.empty()) msg += txt::kOnerilen + windows_[pickSel_].title;
        log(msg);
    }

int App::guessGameWindow(const std::vector<CaptureWindowInfo>& list) {
        static const char* kNotGames[] = {
            "windowsterminal", "explorer", "claude", "opera", "chrome", "msedge", "firefox", "brave", "kimi",
            "msiafterburner", "rtss", "discord", "spotify", "steam", "steamwebhelper", "epicgameslauncher", "code",
            "devenv", "cmd", "powershell", "pwsh", "conhost", "taskmgr", "notepad", "garlyfg", "obs64", "telegram",
            "whatsapp", "applicationframehost", "systemsettings", "textinputhost", "nvidia app", "nvcontainer"};
        int best = 0;
        long long bestArea = -1;
        for (int i = 0; i < static_cast<int>(list.size()); ++i) {
            std::string p = list[i].process;
            for (auto& ch : p) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (p.size() > 4 && p.compare(p.size() - 4, 4, ".exe") == 0) p.resize(p.size() - 4);
            bool known = false;
            for (const char* k : kNotGames) known = known || p == k;
            const long long area = static_cast<long long>(list[i].width) * list[i].height;
            if (!known && area > bestArea) {
                bestArea = area;
                best = i;
            }
        }
        return best;
    }

void App::startLive(uintptr_t hwnd, const std::string& title) {
        demo_.stop();
        // Game profile: a new game loads its saved options (Phase 18).
        const std::string exe = windowProcessName(hwnd);
        if (!exe.empty() && exe != liveProcess_) {
            liveProcess_ = exe;
            autoStart_ = false;
            if (fileExists(profilePath(exe))) {
                loadSettingsFrom(profilePath(exe));
                log(txt::kProfilYuklendi + exe + (autoStart_ ? txt::kOtomatikBaslatmaAcik : ""));
            }
        }
        LiveConfig cfg;
        cfg.settings = currentSettings();
        cfg.hwnd = hwnd;
        cfg.showCounter = settings_.counterVisible;
        cfg.latency = static_cast<LatencyMode>(settings_.latency);
        cfg.targetFps = settings_.targetFps;
        cfg.captureApi = settings_.captureApi;
        cfg.powerSaver = settings_.powerSaver;
        cfg.counterCorner = settings_.counterCorner;
        cfg.counterScale = static_cast<float>(settings_.counterScale);
        cfg.counterDetail = settings_.counterDetail;
        std::string err;
        lastLiveError_.clear();
        lastLiveWarning_.clear();
        lastLiveStatus_.clear();
        liveStallReported_ = false;
        if (!live_.start(cfg, &err)) {
            log(txt::kHataOyunModuBaslatilamadi + err);
            return;
        }
        liveHwnd_ = hwnd;
        liveTitle_ = title;
        saveProfile();
        log("Oyun modu: '" + title + "' · " +
            (adaptiveMode() ? std::string("ekrana uyarla") : std::to_string(cfg.settings.multiplier) + "x") +
            txt::kOyunPenceresineGecinOverlay);
    }

void App::stopLive() {
        const bool stopped = live_.stop(3000);
        if (!stopped && !live_.stuckStack().empty()) log(txt::kTakilanCagriYigini + live_.stuckStack());
        if (!stopped)
            log(txt::kHataOyunModu3 + lastLiveStatus_ + txt::kAdiminda + live_.stuckIn() +
                " çağrısında takılı); arka planda bırakıldı. "
                "Sorun sürerse GarlyFG'yi kapatıp yeniden açın.");
        liveHwnd_ = 0;
        autoSuppress_ = liveProcess_;  // do not auto-start it again while it stays in front
        log("Oyun modu durduruldu.");
    }

void App::handleHotkey(const HotkeyListener::Event& e) {
        if (e.kind == HotkeyListener::Kind::Counter) {
            changeOption(kCounter, +1);
            live_.setCounterVisible(settings_.counterVisible);
            log(std::string(txt::kCtrlAltHOverlay) + (settings_.counterVisible ? txt::kAcik : txt::kKapali));
            return;
        }
        if (e.kind == HotkeyListener::Kind::Multiplier) {
            changeOption(kMultiplier, +1);
            log(txt::kCtrlAltMCarpan + options_[kMultiplier].values[options_[kMultiplier].index]);
            return;
        }
        if (live_.running()) {
            log(txt::kCtrlAltGOyun);
            stopLive();
            return;
        }
        // Start on whatever window the player is looking at, if it is capturable (not our console).
        for (const auto& w : listCaptureWindows()) {
            if (reinterpret_cast<HWND>(w.hwnd) != e.foreground) continue;
            std::string proc = w.process;
            for (auto& ch : proc) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (proc == "windowsterminal.exe" || proc == "conhost.exe" || proc == "openconsole.exe") break;
            startLive(w.hwnd, w.title);
            return;
        }
        log(txt::kCtrlAltGOnde);
    }

bool App::handlePickerKey(const KeyEvent& ev) {
        if (!picker_) return false;
        const int n = static_cast<int>(windows_.size());
        switch (ev.key) {
            case Key::Up: if (n) pickSel_ = (pickSel_ + n - 1) % n; break;
            case Key::Down:
            case Key::Tab: if (n) pickSel_ = (pickSel_ + 1) % n; break;
            case Key::Escape: picker_ = false; break;
            case Key::Enter:
                if (n) {
                    picker_ = false;
                    startLive(windows_[pickSel_].hwnd, windows_[pickSel_].title);
                }
                break;
            case Key::Char:
                if (std::tolower(static_cast<unsigned char>(ev.ch)) == 'r') openPicker();
                if (std::tolower(static_cast<unsigned char>(ev.ch)) == 't') launchTestGame();
                if (std::tolower(static_cast<unsigned char>(ev.ch)) == 'q' ||
                    std::tolower(static_cast<unsigned char>(ev.ch)) == 'o')
                    picker_ = false;
                break;
            default: break;
        }
        return true;
    }
// The test game (fg_testwindow next to garlyfg.exe): started without a console (its output would draw into this
// terminal); tick() starts game mode on its window once it is open.
void App::launchTestGame() {
        wchar_t self[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, self, MAX_PATH);
        const std::filesystem::path dir = std::filesystem::path(self).parent_path();
        std::filesystem::path exe = dir / L"fg_testwindow.exe";  // build folder
        std::error_code ec;
        if (!std::filesystem::exists(exe, ec)) exe = dir / L"tools" / L"fg_testwindow.exe";  // release package
        if (!std::filesystem::exists(exe, ec)) {
            log(txt::kTestOyunuYok);
            return;
        }
        std::wstring cmd = L"\"" + exe.wstring() + L"\" --fps 40";
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                            exe.parent_path().wstring().c_str(), &si, &pi)) {
            log(txt::kTestOyunuYok);
            return;
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        picker_ = false;
        testGameLaunched_ = nowSeconds();
        log(txt::kTestOyunuBaslatildi);
    }

void App::openProfiles() {
        profileList_.clear();
        const std::filesystem::path dir = std::filesystem::path(profilePath("x")).parent_path();
        std::error_code ec;
        if (std::filesystem::exists(dir, ec))
            for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
                if (!e.is_regular_file(ec) || e.path().extension() != ".ini") continue;
                AppSettings s;
                if (!readSettingsState(e.path().string(), s)) continue;
                ProfileEntry p;
                p.exe = e.path().stem().string();
                p.autoStart = s.autoStart;
                const char* q[] = {"Performans", "Dengeli", "Kalite"};
                p.summary = (s.targetFps != 0.0 ? std::string("ekrana uyarla") : std::to_string(s.engine.multiplier) + "x") +
                            " · " + q[std::clamp(static_cast<int>(s.engine.quality), 0, 2)] +
                            (s.powerSaver ? txt::kGucTasarrufu : "");
                profileList_.push_back(p);
            }
        std::sort(profileList_.begin(), profileList_.end(),
                  [](const ProfileEntry& a, const ProfileEntry& b) { return a.exe < b.exe; });
        profSel_ = std::clamp(profSel_, 0, std::max(0, static_cast<int>(profileList_.size()) - 1));
        profDeleteArmed_ = false;
        profiles_ = true;
    }

bool App::handleProfilesKey(const KeyEvent& ev) {
        if (!profiles_) return false;
        const int n = static_cast<int>(profileList_.size());
        const char ch = ev.key == Key::Char ? static_cast<char>(std::tolower(static_cast<unsigned char>(ev.ch))) : 0;
        const bool armed = profDeleteArmed_;
        profDeleteArmed_ = false;
        if (ev.key == Key::Up && n) {
            profSel_ = (profSel_ + n - 1) % n;
        } else if ((ev.key == Key::Down || ev.key == Key::Tab) && n) {
            profSel_ = (profSel_ + 1) % n;
        } else if (ev.key == Key::Escape || ch == 'l' || ch == 'q') {
            profiles_ = false;
        } else if (n && ev.key == Key::Enter) {
            loadSettingsFrom(profilePath(profileList_[profSel_].exe));
            saveSettings();
            log(txt::kProfilAyarlariYuklendi + profileList_[profSel_].exe);
        } else if (n && ch == 'w') {
            // Current settings into the selected profile; its auto start flag is kept.
            AppSettings s = settings_;
            s.autoStart = profileList_[profSel_].autoStart;
            if (writeSettingsState(profilePath(profileList_[profSel_].exe), s, true))
                log(txt::kGecerliAyarlarProfileYazildi + profileList_[profSel_].exe);
            openProfiles();
        } else if (n && ch == 't') {
            const std::string path = profilePath(profileList_[profSel_].exe);
            AppSettings s;
            if (readSettingsState(path, s)) {
                s.autoStart = !s.autoStart;
                writeSettingsState(path, s, true);
                log(profileList_[profSel_].exe + txt::kOtomatikBaslatma + (s.autoStart ? txt::kAcik2 : txt::kKapali2));
            }
            openProfiles();
        } else if (n && ch == 'x') {
            if (!armed) {
                profDeleteArmed_ = true;
                log(profileList_[profSel_].exe + txt::kProfiliniSilmekIcinX);
            } else {
                std::error_code ec;
                const std::string exe = profileList_[profSel_].exe;
                if (std::filesystem::remove(profilePath(exe), ec)) log("Profil silindi: " + exe);
                else log("HATA: profil silinemedi: " + exe);
                openProfiles();
            }
        }
        return true;
    }

void App::testProfiles(bool on) {
        if (on) openProfiles();
        else profiles_ = false;
    }

bool App::liveRunning() const { return live_.running(); }
#else
bool App::liveRunning() const { return false; }
#endif

void App::handleKey(const KeyEvent& ev) {
#if defined(GARLYFG_HAS_LIVE)
        if (wizard_) {  // any key closes the setup hints
            wizard_ = false;
            saveSettings();
            return;
        }
        if (handlePickerKey(ev)) return;
        if (handleProfilesKey(ev)) return;
        if (ev.key == Key::Char && std::tolower(static_cast<unsigned char>(ev.ch)) == 'l') {
            openProfiles();
            return;
        }
        if (ev.key == Key::Char && std::tolower(static_cast<unsigned char>(ev.ch)) == 'y') {
            hints_ = querySystemHints();
            wizard_ = true;
            return;
        }
        if (ev.key == Key::Char && std::tolower(static_cast<unsigned char>(ev.ch)) == 't' && live_.running()) {
            autoStart_ = !autoStart_;
            saveProfile();
            log(liveProcess_ + txt::kOtomatikBaslatma + (autoStart_ ? txt::kAcikOyunOneGelince : txt::kKapali2));
            return;
        }
        // Enter = the main action: apply Frame Gen to a real game. O stops (or also starts) it.
        if (ev.key == Key::Enter) {
            if (live_.running()) log(txt::kOyunModuZatenCalisiyor);
            else openPicker();
            return;
        }
        if (ev.key == Key::Char && std::tolower(static_cast<unsigned char>(ev.ch)) == 'o') {
            if (live_.running()) stopLive();
            else openPicker();
            return;
        }
#endif
        switch (ev.key) {
            case Key::Up: selected_ = (selected_ + visibleOptCount() - 1) % visibleOptCount(); break;
            case Key::Down:
            case Key::Tab: selected_ = (selected_ + 1) % visibleOptCount(); break;
            case Key::Left: changeOption(selected_, -1); break;
            case Key::Right: changeOption(selected_, +1); break;
            case Key::Enter: toggleDemo(); break;
            case Key::Escape: quit_ = true; break;
            case Key::Char:
                switch (std::tolower(static_cast<unsigned char>(ev.ch))) {
                    case 'q': quit_ = true; break;
                    case 'd': toggleDemo(); break;
                    case 'a':
                        advanced_ = !advanced_;
                        if (selected_ >= visibleOptCount()) selected_ = 0;
                        saveSettings();
                        break;
#if defined(GARLYFG_HAS_LIVE)
                    case 'f':
                        changeOption(kCounter, +1);
                        log(options_[kCounter].index == 0 ? txt::kOverlayFpsSayaciAcik : txt::kOverlayFpsSayaciKapali);
                        break;
#endif
                    case 'b': runBenchmark(); break;
                    case 'k': runQuality(); break;
                    case 's': changeOption(kSlowmo, +1); break;
                    case 'm': changeOption(kMultiplier, +1); break;
                    case 'p': paused_ = !paused_; log(paused_ ? txt::kOnizlemeDuraklatildi : txt::kOnizlemeDevamEdiyor); break;
                    default: break;
                }
                break;
            default: break;
        }
    }

void App::startDemo() {
        DemoConfig cfg = currentConfig();
        demo_.start(cfg, previewW_, previewH_);
        shown_ = 0;
        fpsWindowStart_ = nowSeconds();
        fpsWindowFrames_ = 0;
        nextShow_ = 0;
        history_.clear();
        lastReal_ = -1;
        current_ = PreviewFrame{};
        log(txt::kDemoBasladi + std::to_string(cfg.width) + "x" + std::to_string(cfg.height) + ", " +
            std::to_string(cfg.settings.multiplier) + "x, " + options_[kScene].values[options_[kScene].index] + ", " +
            options_[kFps].values[options_[kFps].index] + " FPS temel");
    }

void App::tick(double now) {
#if defined(GARLYFG_HAS_LIVE)
        HotkeyListener::Event hk;
        while (hotkeys_.poll(hk)) handleHotkey(hk);
        if (testGameLaunched_ > 0.0) {
            const CaptureWindowInfo tw = findCaptureWindow("GarlyFG Test");
            if (tw.hwnd) {
                testGameLaunched_ = 0.0;
                if (live_.running()) stopLive();
                startLive(tw.hwnd, tw.title);
            } else if (now - testGameLaunched_ > 10.0) {
                testGameLaunched_ = 0.0;
                log(txt::kTestOyunuAcilmadi);
            }
        }
        // Auto start (Phase 18): a game whose profile has "otobaslat" comes to the front.
        if (!live_.running() && !picker_ && now - lastAutoScan_ > 2.0) {
            lastAutoScan_ = now;
            const uintptr_t fgw = foregroundWindow();
            const std::string exe = fgw ? windowProcessName(fgw) : std::string();
            if (exe != autoSuppress_) autoSuppress_.clear();
            if (!exe.empty() && exe != autoSuppress_ && fileExists(profilePath(exe))) {
                bool on = false;
                if (std::FILE* f = std::fopen(profilePath(exe).c_str(), "r")) {
                    char line[128];
                    while (std::fgets(line, sizeof(line), f)) on = on || std::string(line).rfind("otobaslat=1", 0) == 0;
                    std::fclose(f);
                }
                if (on) {
                    const CaptureWindowInfo wi = windowInfo(fgw);
                    log(txt::kOtomatikBaslatma2 + exe);
                    startLive(fgw, wi.title);
                }
            }
        }
        {
            const LiveStats ls = live_.stats();
            // Every status change of game mode goes to the log (start-up steps show where it got stuck).
            if (live_.running() && ls.status != lastLiveStatus_) {
                lastLiveStatus_ = ls.status;
                liveStatusSince_ = now;
                liveStallReported_ = false;
                log("Oyun modu: " + ls.status);
            }
            if (live_.running() && !liveStallReported_ && now - liveStatusSince_ > 10.0 &&
                ls.status != txt::kCalisiyor && ls.status.find("overlay gizli") == std::string::npos) {
                liveStallReported_ = true;
                log("HATA: oyun modu 10 saniyedir \"" + ls.status + txt::kAdiminda2 +
                    (ls.status == "ilk kare bekleniyor"
                         ? std::string("Oyun kare göndermiyor: özel (exclusive) tam ekran yakalanamaz; oyunu pencereli / "
                                       "kenarlıksız tam ekrana alın.")
                         : std::string("O ile durdurun; oyunu kenarlıksız tam ekrana alıp yeniden deneyin. Sürerse "
                                       "'garlyfg --diag' raporunu paylaşın.")));
            }
            if (!ls.error.empty() && ls.error != lastLiveError_) {
                lastLiveError_ = ls.error;
                log("HATA: " + ls.error);
            }
            if (warningKind(ls.warning) != warningKind(lastLiveWarning_)) {
                lastLiveWarning_ = ls.warning;
                if (!ls.warning.empty()) log("UYARI: " + ls.warning);
            }
            if (liveHwnd_ && !live_.running()) {
                liveHwnd_ = 0;
                log("Oyun modu sona erdi: " + ls.status);
            }
            if (live_.running() && ls.realFrames != lastLiveReal_) {
                lastLiveReal_ = ls.realFrames;
                liveHistory_.push_back(static_cast<float>(ls.motionMs + ls.interpMs * std::max(0.0, ls.ratio - 1.0)));
                if (liveHistory_.size() > 200) liveHistory_.pop_front();
            }
        }
#endif
        const DemoStats st = demo_.stats();
        if (!st.error.empty() && st.error != lastError_) {
            lastError_ = st.error;
            log("HATA: " + st.error);
        }
        if (st.realFrames != lastReal_ && st.realFrames > 1) {
            lastReal_ = st.realFrames;
            history_.push_back(static_cast<float>(st.submitMs));
            if (history_.size() > 200) history_.pop_front();
        }
        if (!demo_.running() || paused_) {
            nextShow_ = 0;
            return;
        }
        const double interval = slowmoFactor() / (baseFps() * multiplier());
        if (nextShow_ == 0) nextShow_ = now;
        while (now >= nextShow_) {
            PreviewFrame f;
            if (!demo_.popFrame(f)) {
                ++underflows_;
                nextShow_ = now + interval * 0.25;
                break;
            }
            current_ = std::move(f);
            ++shown_;
            ++fpsWindowFrames_;
            nextShow_ += interval;
            if (now - nextShow_ > 0.25) nextShow_ = now;  // too far behind: resync
        }
        if (now - fpsWindowStart_ >= 1.0) {
            effectiveFps_ = fpsWindowFrames_ / (now - fpsWindowStart_) * slowmoFactor();
            fpsWindowFrames_ = 0;
            fpsWindowStart_ = now;
        }
    }

void App::log(const std::string& s) {
        std::lock_guard<std::mutex> lk(logMutex_);
        logs_.push_back(s);
        while (logs_.size() > 100) logs_.pop_front();
        // Mirror to %LOCALAPPDATA%/GarlyFG/garlyfg.log so problems can be reported after the fact.
        if (!logFile_) {
            const char* base = std::getenv("LOCALAPPDATA");
            const std::string dir = std::string(base ? base : ".") + "/GarlyFG";
#if defined(_WIN32)
            CreateDirectoryA(dir.c_str(), nullptr);
#endif
            logFile_ = std::fopen((dir + "/garlyfg.log").c_str(), "w");
        }
        if (logFile_) {
            const char* level = s.rfind("HATA", 0) == 0 ? "HATA"
                                : s.rfind("UYARI", 0) == 0 ? "UYARI" : "BILGI";
            std::fprintf(logFile_, "[%9.3f] [%s] %s\n", nowSeconds() - logStart_, level, s.c_str());
            std::fflush(logFile_);
        }
    }

DemoRunner& App::demo() { return demo_; }

void App::buildOptions(const CliOptions& cli) {
        options_.resize(kOptCount);
        options_[kBackend] = {"Backend", {"Otomatik", "CPU"}, 0};
#if defined(GARLYFG_HAS_D3D11)
        options_[kBackend].values.push_back("D3D11 (GPU)");
#endif
        if (cli.settings.backend == BackendType::CPU) options_[kBackend].index = 1;
        if (cli.settings.backend == BackendType::D3D11 && options_[kBackend].values.size() > 2) options_[kBackend].index = 2;

        // Frame generation GPU (Phase 15): may differ from the GPU driving the monitor (dual GPU).
        options_[kAdapter] = {"FG GPU'su", {"Otomatik"}, 0};
        for (size_t i = 0; i < adapters_.size(); ++i) {
            options_[kAdapter].values.push_back(adapters_[i].name);
            if (adapters_[i].index == cli.settings.adapterIndex) options_[kAdapter].index = static_cast<int>(i) + 1;
        }
        options_[kLatency] = {"Gecikme", {txt::kDusuk, "Dengeli", txt::kPuruzsuz, "Ultra (tahmin)", "Otomatik"},
                              static_cast<int>(cli.latency)};
        options_[kFlow] = {txt::kAkisOlcegi, {"Otomatik", "%100", "%50", "%25", "%12.5"},
                           cli.settings.flowLevel < 0 ? 0 : std::min(cli.settings.flowLevel, 3) + 1};
        options_[kCounter] = {txt::kFpsSayaci, {txt::kAcik3, txt::kKapali3}, cli.noCounter ? 1 : 0};

        // "Ekrana uyarla" (Phase 10): fractional multiplier that fills the display refresh (game mode).
        options_[kMultiplier] = {txt::kCarpan, {"2x", "3x", "4x", "Ekrana uyarla"},
                                 cli.targetFps != 0.0 ? 3 : cli.settings.multiplier - 2};
        options_[kQuality] = {"Kalite", {"Performans", "Dengeli", "Kalite"}, static_cast<int>(cli.settings.quality)};
        options_[kScene] = {"Sahne", {"Nesneler", txt::kKaydirma, txt::kDonme, txt::kHizliHareket, "Sahne kesmesi", txt::kCokHizliHareket, txt::kYariSaydamHud, "Solma", txt::kParcaciklar, txt::kIvmeliHareket},
                            static_cast<int>(cli.scene)};
        options_[kFps] = {"Temel FPS", {"24", "30", "40", "45", "60"}, 1};
        for (size_t i = 0; i < options_[kFps].values.size(); ++i)
            if (std::atof(options_[kFps].values[i].c_str()) == cli.fps) options_[kFps].index = static_cast<int>(i);
        options_[kRes] = {txt::kCozunurluk, {"640x360", "1280x720", "1920x1080", "2560x1440"}, 1};
        for (size_t i = 0; i < options_[kRes].values.size(); ++i) {
            int w = 0, h = 0;
            std::sscanf(options_[kRes].values[i].c_str(), "%dx%d", &w, &h);
            if (w == cli.width && h == cli.height) options_[kRes].index = static_cast<int>(i);
        }
        options_[kSceneDetect] = {txt::kKesmeAlgila, {txt::kAcik3, txt::kKapali3}, cli.settings.sceneChangeDetection ? 0 : 1};
        options_[kHud] = {"HUD koruma", {txt::kAcik3, txt::kKapali3}, cli.settings.hudProtection ? 0 : 1};
        options_[kNeural] = {txt::kNoralIyilestirme, {txt::kKapali3, txt::kAcikDeneysel}, cli.settings.neuralRefine ? 1 : 0};
        options_[kPower] = {txt::kGucTasarrufu2, {txt::kKapali3, txt::kAcik3}, cli.powerSaver ? 1 : 0};
        {
            std::vector<std::string> tv;
            for (double v : kTargetChoices) tv.push_back(v < 0 ? std::string("Ekran Hz") : std::to_string(static_cast<int>(v)));
            options_[kTarget] = {"Hedef FPS", tv, targetChoiceIndex(cli.targetFps > 0 ? cli.targetFps : -1.0)};
        }
        options_[kCounterPos] = {txt::kSayacKonumu, {txt::kSolUst, txt::kSagUst, "Sol alt", txt::kSagAlt}, std::clamp(cli.counterCorner, 0, 3)};
        options_[kCaptureApi] = {"Yakalama", {"Otomatik (WGC)", "WGC", "DXGI (deneysel)"}, std::clamp(cli.captureApi, 0, 2)};
        options_[kFallback] = {txt::kHizliHareketFallback, {txt::kKapali3, "Normal", txt::kYuksek},
                               cli.settings.fallbackStrength <= 0.0f ? 0 : (cli.settings.fallbackStrength < 0.75f ? 1 : 2)};
        options_[kSlowmo] = {txt::kAgirCekim, {"Yok", txt::k2xYavas, txt::k4xYavas, txt::k8xYavas}, 0};
        settings_ = settingsFromOptions(cli, options_, adapters_);
    }

double App::slowmoFactor() const { return static_cast<double>(1 << settings_.slowMo); }

double App::baseFps() const { return settings_.demoFps; }

int App::multiplier() const { return settings_.engine.multiplier; }

bool App::adaptiveMode() const { return settings_.targetFps != 0.0; }

FGSettings App::currentSettings() const { return settings_.engine; }

DemoConfig App::currentConfig() const {
        DemoConfig cfg;
        cfg.settings = currentSettings();
        cfg.scene = settings_.scene;
        cfg.baseFps = settings_.demoFps;
        cfg.width = settings_.demoWidth;
        cfg.height = settings_.demoHeight;
        return cfg;
    }

void App::changeOption(int opt, int dir) {
        Option& o = options_[opt];
        const int n = static_cast<int>(o.values.size());
        o.index = (o.index + dir + n) % n;
        updateSettingFromOption(settings_, opt, options_, adapters_);
        saveSettings();
        const bool demoOnly = opt == kScene || opt == kFps || opt == kRes || opt == kSlowmo;
        if (opt != kSlowmo && demo_.running()) startDemo();  // apply immediately
#if defined(GARLYFG_HAS_LIVE)
        if (!demoOnly && live_.running()) startLive(liveHwnd_, liveTitle_);
#else
        (void)demoOnly;
#endif
    }

int App::visibleOptCount() const { return advanced_ ? kOptCount : kBasicOptCount; }

void App::saveSettings() const { writeSettings(settingsPath(), false); }

void App::saveProfile() const {
        if (!liveProcess_.empty()) writeSettings(profilePath(liveProcess_), true);
    }

void App::writeSettings(const std::string& path, bool profile) const {
        AppSettings state = settings_;
        state.advanced = advanced_;
        state.autoStart = autoStart_;
        (void)writeSettingsState(path, state, profile);
    }

void App::loadSettings() { loadSettingsFrom(settingsPath()); }

void App::loadSettingsFrom(const std::string& path) {
        if (!readSettingsState(path, settings_)) return;
        advanced_ = settings_.advanced;
        autoStart_ = settings_.autoStart;
        syncOptionsFromSettings(settings_, options_, adapters_);
        if (settings_.sourceVersion < 2) {
            writeSettings(path, path != settingsPath());
            settings_.sourceVersion = 2;
            log(txt::kAyarlarSurum2Bicimine + path);
        }
    }

void App::toggleDemo() {
#if defined(GARLYFG_HAS_LIVE)
        // Enter must never stop the game mode by accident (users press it to "start").
        if (live_.running()) {
            log(txt::kOyunModuZatenCalisiyor);
            return;
        }
#endif
        if (demo_.running()) {
            demo_.stop();
            log("Demo durduruldu.");
        } else {
            startDemo();
        }
    }

bool App::taskBusy() {
        if (taskBusy_) {
            log(txt::kBirTestZatenCalisiyor);
            return true;
        }
        if (task_.joinable()) task_.join();
        return false;
    }

void App::runBenchmark() {
        if (taskBusy()) return;
        const bool wasRunning = demo_.running();
        if (wasRunning) demo_.stop();
#if defined(GARLYFG_HAS_LIVE)
        if (live_.running()) stopLive();
#endif
        FGSettings s = currentSettings();
        taskBusy_ = true;
        log("Benchmark başlıyor (1920x1080, 2x/3x/4x)...");
        task_ = std::thread([this, s]() mutable {
            std::string err;
            auto fg = createAndInitialize(s, 1920, 1080, &err);
            if (!fg) {
                log(txt::kBenchmarkHatasi + err);
            } else {
                log("  " + fg->name() + " | " + fg->deviceName());
                ThreadPool pool;
                for (int m = 2; m <= 4; ++m) {
                    const BenchResult r = benchmark(*fg, m, fg->type() == BackendType::CPU ? 3 : 30, &pool);
                    char b[200];
                    std::snprintf(b, sizeof(b),
                                  "  %dx: hareket %.2f ms + ara kare %.2f ms x%d = %.2f ms -> maks %.0f temel / %.0f çıkış FPS",
                                  m, r.motionMs, r.interpMs, m - 1, r.perRealFrameMs, r.maxBaseFps, r.maxOutputFps);
                    log(b);
                }
            }
            log(txt::kBenchmarkTamamlandi);
            taskBusy_ = false;
        });
    }

void App::runQuality() {
        if (taskBusy()) return;
        FGSettings s = currentSettings();
        const SceneType scene = static_cast<SceneType>(options_[kScene].index);
        taskBusy_ = true;
        log(std::string(txt::kKaliteTestiBasliyorSahne) + toString(scene) + ", 960x540)...");
        task_ = std::thread([this, s, scene]() {
            std::string err;
            auto fg = createAndInitialize(s, 960, 540, &err);
            if (!fg) {
                log(txt::kKaliteTestiHatasi + err);
            } else {
                ThreadPool pool;
                const QualityResult q = evaluateQuality(*fg, scene, s.multiplier, 4, &pool);
                char b[220];
                std::snprintf(b, sizeof(b), "  GarlyFG PSNR %.2f dB SSIM %.4f | karışım %.2f dB | kopya %.2f dB | kesme %d/%d",
                              q.psnrFG, q.ssimFG, q.psnrBlend, q.psnrDup, q.sceneCutsDetected, q.pairs);
                log(b);
                log(q.psnrFG > q.psnrBlend ? txt::kSonucGarlyfgNaifKarisimdan : txt::kSonucDikkatKarisimdanIyi);
            }
            taskBusy_ = false;
        });
    }
#if defined(GARLYFG_HAS_LIVE)
void App::testOpenPicker() { openPicker(); }

void App::testClosePicker() { picker_ = false; }

void App::testWizard(bool on) {
        hints_ = querySystemHints();
        wizard_ = on;
    }
#endif

int runUiTest(const CliOptions& cli) {
    App app(cli);
    Canvas canvas;
    canvas.resize(140, 45);
    app.draw(canvas);  // computes preview size
    app.startDemo();
    const double start = nowSeconds();
    while (nowSeconds() - start < 2.0) {
        app.tick(nowSeconds());
        app.draw(canvas);
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    app.draw(canvas);
    std::cout << canvas.plainText();
    const DemoStats st = app.demo().stats();
    app.demo().stop();
    std::cout << "ui-test: " << st.realFrames << txt::kGercekKareIslendiBackend << st.backendName << "\n";
#if defined(GARLYFG_HAS_LIVE)
    app.testOpenPicker();
    app.draw(canvas);
    std::cout << txt::kNOyunModuPencere << canvas.plainText();
    app.testClosePicker();
    app.testWizard(true);
    app.draw(canvas);
    std::cout << txt::kNKurulumOnerileriN << canvas.plainText();
    app.testWizard(false);
    app.testProfiles(true);
    app.draw(canvas);
    std::cout << "\n--- profiller ---\n" << canvas.plainText();
    app.testProfiles(false);
    // If fg_testwindow is open, also exercise the live (game mode) screens.
    // --capture METİN: exercise the same path against another window (e.g. a real game) for --seconds (default 3).
    const CaptureWindowInfo tw = findCaptureWindow(cli.capture.empty() ? "GarlyFG Test" : cli.capture);
    if (tw.hwnd) {
        app.startLive(tw.hwnd, tw.title);
        const double t0 = nowSeconds();
        const double runFor = cli.seconds > 0 ? cli.seconds : 3.0;
        while (nowSeconds() - t0 < runFor) {
            app.tick(nowSeconds());
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        app.draw(canvas);
        std::cout << "\n--- oyun modu ---\n" << canvas.plainText();
        app.stopLive();
    }
#endif
    return st.realFrames > 1 && st.error.empty() ? 0 : 1;
}

int runInteractive(const CliOptions& cli) {
    Terminal term;
    if (!term.open()) {
        std::cerr << txt::kTerminalAcilamadiKonsolDegil;
        return 1;
    }
    App app(cli, !cli.anyArgs);  // plain `garlyfg` restores the saved settings
    Canvas front, back;
    int lastW = 0, lastH = 0;
    while (!app.quit()) {
        KeyEvent ev;
        bool resized = false;
        while (term.poll(ev)) {
            if (ev.key == Key::Resize) resized = true;
            else app.handleKey(ev);
        }
        int cols = 0, rows = 0;
        term.size(cols, rows);
        cols = std::max(cols - 1, 20);  // keep the last column free: avoids auto-wrap scrolling
        rows = std::max(rows, 10);
        const bool full = resized || cols != lastW || rows != lastH;
        if (full) {
            lastW = cols;
            lastH = rows;
            front.resize(cols, rows);
            back.resize(0, 0);
        }
        app.tick(nowSeconds());
        if (cols < 90 || rows < 28) {
            front.clear(theme::kBg);
            front.text(1, 1, txt::kPencereCokKucukEn + std::to_string(cols) + "x" +
                                 std::to_string(rows) + ")", theme::kBad, true);
            front.text(1, 3, txt::kQCikis, theme::kDim);
        } else {
            app.draw(front);
        }
        term.write(front.render(full ? nullptr : &back));
        back = front;
        std::this_thread::sleep_for(std::chrono::milliseconds(8));
    }
    term.close();
    return 0;
}

}  // namespace gfg::app

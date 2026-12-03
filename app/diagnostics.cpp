// Crash dumps and the diagnostic report (Phase 19).
#include "diagnostics.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

#include "garlyfg/gpu_info.hpp"
#include "garlyfg/garlyfg.hpp"
#if defined(GARLYFG_HAS_LIVE)
#include "garlyfg/live.hpp"
#endif

#if defined(_WIN32)
#include <windows.h>
#include <dbghelp.h>
#endif

namespace gfg::diag {

namespace fs = std::filesystem;

std::string dataDir() {
    const char* base = std::getenv("LOCALAPPDATA");
    return std::string(base ? base : ".") + "/GarlyFG";
}

namespace {

std::string stamp() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
#if defined(_WIN32)
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char b[32];
    std::strftime(b, sizeof(b), "%Y%m%d_%H%M%S", &tm);
    return b;
}

#if defined(_WIN32)
LONG WINAPI onCrash(EXCEPTION_POINTERS* ep) {
    const std::string dir = dataDir() + "/crash";
    std::error_code ec;
    fs::create_directories(dir, ec);
    const std::string path = dir + "/garlyfg_" + stamp() + ".dmp";
    HANDLE f = CreateFileA(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION mei{};
        mei.ThreadId = GetCurrentThreadId();
        mei.ExceptionPointers = ep;
        mei.ClientPointers = FALSE;
        MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), f,
                          static_cast<MINIDUMP_TYPE>(MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory),
                          &mei, nullptr, nullptr);
        CloseHandle(f);
        std::fprintf(stderr, "\nGarlyFG çöktü. Döküm: %s\n'garlyfg --diag' ile tanı raporu oluşturup dökümle birlikte paylaşın.\n",
                     path.c_str());
    }
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif

void appendFile(std::ostringstream& o, const std::string& title, const std::string& path, size_t lastLines) {
    o << "\n== " << title << " (" << path << ")\n";
    std::ifstream in(path);
    if (!in) {
        o << "(yok)\n";
        return;
    }
    std::vector<std::string> lines;
    for (std::string l; std::getline(in, l);) lines.push_back(l);
    const size_t from = lines.size() > lastLines ? lines.size() - lastLines : 0;
    for (size_t i = from; i < lines.size(); ++i) o << lines[i] << "\n";
}

}  // namespace

void installCrashHandler() {
#if defined(_WIN32)
    SetUnhandledExceptionFilter(onCrash);
#endif
}

std::string writeReport(const std::string& outDir) {
    std::ostringstream o;
    o << "GarlyFG tanı raporu\n";
    o << "sürüm: " << GARLYFG_VERSION_STRING << "\n";
    o << "zaman: " << stamp() << "\n";
#if defined(_WIN32)
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    if (auto rtl = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"))) {
        OSVERSIONINFOW v{};
        v.dwOSVersionInfoSize = sizeof(v);
        if (rtl(&v) == 0) o << "Windows: " << v.dwMajorVersion << "." << v.dwMinorVersion << " derleme " << v.dwBuildNumber << "\n";
    }
#endif
    o << "\n== Ekran kartları\n";
    for (const AdapterInfo& a : enumerateAdapters())
        o << a.index << ": " << a.name << " | " << a.vendorName << " | VRAM " << a.dedicatedVideoMemory / (1024 * 1024) << " MB"
          << (a.software ? " | yazılım" : "") << "\n";
#if defined(GARLYFG_HAS_LIVE)
    const SystemHints h = querySystemHints();
    // HDR on its own line: "off" was only implied by a missing suffix and easy to overlook in a report.
    o << "\n== Sistem\nekran GPU'su: " << h.displayGpu << "\nekran: " << h.refreshHz << " Hz"
      << "\nHDR (Windows, ana monitör): " << (h.hdr ? "açık (oyun modu scRGB / FP16 kullanır)" : "kapalı")
      << "\nHAGS: " << (h.hags < 0 ? "bilinmiyor" : (h.hags ? "açık" : "kapalı"))
      << "\nVRR (yırtılmalı sunum desteği): " << (h.tearing ? "var" : "yok")
      << "\nWindows pencereli VRR ayarı: " << (h.windowedVrr < 0 ? "bilinmiyor" : (h.windowedVrr ? "açık" : "kapalı")) << "\n";
#endif
    const char* appdata = std::getenv("APPDATA");
    const std::string cfgDir = std::string(appdata ? appdata : ".") + "/GarlyFG";
    appendFile(o, "Ayarlar", cfgDir + "/ayarlar.ini", 100);
    o << "\n== Oyun profilleri\n";
    std::error_code ec;
    if (fs::exists(cfgDir + "/profiller", ec))
        for (const auto& e : fs::directory_iterator(cfgDir + "/profiller", ec)) o << e.path().filename().string() << "\n";
    appendFile(o, "Son log satırları", dataDir() + "/garlyfg.log", 200);
    o << "\n== Son 5 yerel oturum özeti\n";
    std::vector<fs::path> sessions;
    if (fs::exists(dataDir() + "/oturumlar", ec))
        for (const auto& e : fs::directory_iterator(dataDir() + "/oturumlar", ec))
            if (e.is_regular_file(ec) && e.path().extension() == ".txt") sessions.push_back(e.path());
    std::sort(sessions.rbegin(), sessions.rend());  // timestamp filenames: newest first
    if (sessions.size() > 5) sessions.resize(5);
    std::reverse(sessions.begin(), sessions.end());  // report in chronological order
    if (sessions.empty()) o << "(yok)\n";
    for (const auto& session : sessions) appendFile(o, session.filename().string(), session.string(), 300);
    o << "\n== Çökme dökümleri\n";
    if (fs::exists(dataDir() + "/crash", ec))
        for (const auto& e : fs::directory_iterator(dataDir() + "/crash", ec))
            o << e.path().string() << " (" << e.file_size(ec) / 1024 << " KB)\n";

    const std::string dir = outDir.empty() ? dataDir() : outDir;
    fs::create_directories(dir, ec);
    const std::string path = dir + "/garlyfg_tani_" + stamp() + ".txt";
    std::ofstream f(path, std::ios::binary);
    const char bom[3] = {static_cast<char>(0xEF), static_cast<char>(0xBB), static_cast<char>(0xBF)};
    f.write(bom, 3);  // UTF-8 BOM: Notepad / PowerShell show the Turkish text correctly
    f << o.str();
    return f ? path : std::string();
}

}  // namespace gfg::diag

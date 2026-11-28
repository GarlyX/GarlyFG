#include "live/system_info.hpp"

#include "garlyfg/live.hpp"

#include <dwmapi.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <algorithm>
#include <string>

namespace gfg {

// Refresh rate of the monitor that shows `window` (multi-monitor setups mix e.g. 200 Hz and 75 Hz).
double displayRefreshHz(HWND window) {
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &mi)) {
        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1)
            return static_cast<double>(dm.dmDisplayFrequency);
    }
    DWM_TIMING_INFO info{};
    info.cbSize = sizeof(info);
    if (SUCCEEDED(DwmGetCompositionTimingInfo(nullptr, &info)) && info.rateRefresh.uiDenominator != 0)
        return static_cast<double>(info.rateRefresh.uiNumerator) / info.rateRefresh.uiDenominator;
    return 0.0;
}

std::string windowTitle(HWND w) {
    wchar_t buf[256];
    GetWindowTextW(w, buf, 256);
    const int n = WideCharToMultiByte(CP_UTF8, 0, buf, -1, nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(std::max(0, n - 1)), '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, buf, -1, s.data(), n, nullptr, nullptr);
    return s;
}

// Windows "Hardware-accelerated GPU scheduling" for the adapter: -1 unknown, 0 off, 1 on.
// Asked from the kernel graphics driver (D3DKMT, WDDM 2.7 caps) for the adapter LUID, loaded at run time from gdi32.
int queryHags(LUID luid) {
    struct OpenFromLuid { LUID luid; UINT hAdapter; };
    struct QueryInfo { UINT hAdapter; int type; void* data; UINT size; };
    struct Close { UINT hAdapter; };
    using OpenFn = LONG(APIENTRY*)(OpenFromLuid*);
    using QueryFn = LONG(APIENTRY*)(const QueryInfo*);
    using CloseFn = LONG(APIENTRY*)(const Close*);
    HMODULE gdi = GetModuleHandleW(L"gdi32.dll");
    if (!gdi) gdi = LoadLibraryW(L"gdi32.dll");
    if (!gdi) return -1;
    auto open = reinterpret_cast<OpenFn>(GetProcAddress(gdi, "D3DKMTOpenAdapterFromLuid"));
    auto query = reinterpret_cast<QueryFn>(GetProcAddress(gdi, "D3DKMTQueryAdapterInfo"));
    auto close = reinterpret_cast<CloseFn>(GetProcAddress(gdi, "D3DKMTCloseAdapter"));
    if (!open || !query || !close) return -1;
    OpenFromLuid o{luid, 0};
    if (open(&o) < 0) return -1;
    UINT caps = 0;
    const QueryInfo q{o.hAdapter, 70 /* KMTQAITYPE_WDDM_2_7_CAPS */, &caps, sizeof(caps)};
    const LONG st = query(&q);
    const Close c{o.hAdapter};
    close(&c);
    if (st < 0) return -1;
    return (caps & 2u) ? 1 : 0;  // bit 1: HwSchEnabled
}

// Is the monitor in HDR mode (Windows "Use HDR": ST 2084 / BT.2020 output)?
bool monitorIsHdr(HMONITOR mon) {
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return false;
    Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
    for (UINT a = 0; factory->EnumAdapters1(a, &adapter) != DXGI_ERROR_NOT_FOUND; ++a) {
        Microsoft::WRL::ComPtr<IDXGIOutput> out;
        for (UINT o = 0; adapter->EnumOutputs(o, &out) != DXGI_ERROR_NOT_FOUND; ++o) {
            Microsoft::WRL::ComPtr<IDXGIOutput6> o6;
            DXGI_OUTPUT_DESC1 d{};
            if (SUCCEEDED(out.As(&o6)) && SUCCEEDED(o6->GetDesc1(&d)) && d.Monitor == mon)
                return d.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
        }
    }
    return false;
}

// Name and LUID of the adapter that drives the monitor (dual GPU, Phase 15).
bool displayAdapter(HMONITOR mon, std::string& name, LUID& luid) {
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return false;
    Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
    for (UINT a = 0; factory->EnumAdapters1(a, &adapter) != DXGI_ERROR_NOT_FOUND; ++a) {
        Microsoft::WRL::ComPtr<IDXGIOutput> out;
        for (UINT o = 0; adapter->EnumOutputs(o, &out) != DXGI_ERROR_NOT_FOUND; ++o) {
            DXGI_OUTPUT_DESC od{};
            if (SUCCEEDED(out->GetDesc(&od)) && od.Monitor == mon) {
                DXGI_ADAPTER_DESC1 ad{};
                adapter->GetDesc1(&ad);
                char buf[256];
                const int n = WideCharToMultiByte(CP_UTF8, 0, ad.Description, -1, buf, sizeof(buf), nullptr, nullptr);
                name.assign(buf, n > 0 ? static_cast<size_t>(n - 1) : 0);
                luid = ad.AdapterLuid;
                return true;
            }
        }
    }
    return false;
}

int parseVrrOptimize(const std::string& globalSettings) {
    const std::string key = "VRROptimizeEnable=";
    size_t pos = 0;
    while ((pos = globalSettings.find(key, pos)) != std::string::npos) {
        if (pos == 0 || globalSettings[pos - 1] == ';') {
            const size_t v = pos + key.size();
            if (v < globalSettings.size() && (globalSettings[v] == '0' || globalSettings[v] == '1'))
                return globalSettings[v] - '0';
            return -1;
        }
        pos += key.size();
    }
    return -1;
}

namespace {

bool tearingSupported() {
    Microsoft::WRL::ComPtr<IDXGIFactory5> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return false;
    BOOL allow = FALSE;
    return SUCCEEDED(factory->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allow, sizeof(allow))) && allow;
}

// Windows 10 1903+: Settings -> Display -> Graphics -> "Variable refresh rate" (read only).
int windowedVrrSetting() {
    wchar_t buf[1024] = {};
    DWORD size = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\DirectX\\UserGpuPreferences", L"DirectXUserGlobalSettings",
                     RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS)
        return -1;
    std::string s;
    for (const wchar_t* p = buf; *p; ++p) s.push_back(*p < 128 ? static_cast<char>(*p) : '?');
    return parseVrrOptimize(s);
}

}  // namespace

SystemHints querySystemHints() {
    SystemHints h;
    h.tearing = tearingSupported();
    h.windowedVrr = windowedVrrSetting();
    const HMONITOR primary = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    LUID luid{};
    if (displayAdapter(primary, h.displayGpu, luid)) h.hags = queryHags(luid);
    h.nvidia = h.displayGpu.find("NVIDIA") != std::string::npos;
    h.hdr = monitorIsHdr(primary);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(primary, &mi)) {
        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm)) h.refreshHz = dm.dmDisplayFrequency;
    }
    return h;
}

}  // namespace gfg

#include "system_inventory.hpp"

#if defined(_WIN32)
#include <windows.h>
#include <dxgi.h>
#include <winioctl.h>
#include <wrl/client.h>
#endif

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace gfg::app {

#if defined(_WIN32)
namespace {

std::string narrow(const wchar_t* w, int len = -1) {
    if (!w) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, len, nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, len, s.data(), n, nullptr, nullptr);
    while (!s.empty() && s.back() == '\0') s.pop_back();
    return s;
}

std::string trim(std::string s) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '\0')) s.pop_back();
    size_t i = 0;
    while (i < s.size() && s[i] == ' ') ++i;
    return s.substr(i);
}

std::string regString(HKEY root, const wchar_t* path, const wchar_t* name) {
    wchar_t buf[512] = {};
    DWORD size = sizeof(buf);
    if (RegGetValueW(root, path, name, RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS) return {};
    return trim(narrow(buf));
}

DWORD regDword(HKEY root, const wchar_t* path, const wchar_t* name) {
    DWORD v = 0, size = sizeof(v);
    if (RegGetValueW(root, path, name, RRF_RT_REG_DWORD, nullptr, &v, &size) != ERROR_SUCCESS) return 0;
    return v;
}

void queryOs(SystemInventory::Os& os) {
    const wchar_t* key = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    os.name = regString(HKEY_LOCAL_MACHINE, key, L"ProductName");
    os.version = regString(HKEY_LOCAL_MACHINE, key, L"DisplayVersion");
    const std::string build = regString(HKEY_LOCAL_MACHINE, key, L"CurrentBuildNumber");
    const DWORD ubr = regDword(HKEY_LOCAL_MACHINE, key, L"UBR");
    os.build = build + (ubr ? "." + std::to_string(ubr) : std::string());
    // Windows 11 still reports "Windows 10 ..." as ProductName; the build number tells them apart.
    if (std::atoi(build.c_str()) >= 22000) {
        const size_t p = os.name.find("Windows 10");
        if (p != std::string::npos) os.name.replace(p, 10, "Windows 11");
    }
}

void queryCpu(SystemInventory::Cpu& cpu) {
    const wchar_t* key = L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0";
    cpu.name = regString(HKEY_LOCAL_MACHINE, key, L"ProcessorNameString");
    cpu.vendor = regString(HKEY_LOCAL_MACHINE, key, L"VendorIdentifier");
    cpu.mhz = static_cast<int>(regDword(HKEY_LOCAL_MACHINE, key, L"~MHz"));
    cpu.threads = static_cast<int>(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));
    DWORD len = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &len);
    std::vector<uint8_t> buf(len);
    if (len && GetLogicalProcessorInformationEx(RelationProcessorCore,
                                                reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buf.data()), &len)) {
        for (DWORD off = 0; off < len;) {
            const auto* p = reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buf.data() + off);
            if (p->Relationship == RelationProcessorCore) ++cpu.cores;
            off += p->Size;
        }
    }
}

std::string driverVersion(const LARGE_INTEGER& v, UINT vendor) {
    const unsigned a = HIWORD(v.HighPart), b = LOWORD(v.HighPart), c = HIWORD(v.LowPart), d = LOWORD(v.LowPart);
    char s[64];
    std::snprintf(s, sizeof(s), "%u.%u.%u.%u", a, b, c, d);
    std::string out = s;
    if (vendor == 0x10DE) {  // NVIDIA: the last five digits are the driver release, e.g. 32.0.15.6094 -> 560.94
        const unsigned r = (c % 10) * 10000 + d;
        std::snprintf(s, sizeof(s), "%u.%02u (%s)", r / 100, r % 100, out.c_str());
        out = s;
    }
    return out;
}

void queryGpus(std::vector<SystemInventory::Gpu>& gpus) {
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return;
    Microsoft::WRL::ComPtr<IDXGIAdapter1> a;
    for (UINT i = 0; factory->EnumAdapters1(i, &a) != DXGI_ERROR_NOT_FOUND; ++i, a.Reset()) {
        DXGI_ADAPTER_DESC1 d{};
        if (FAILED(a->GetDesc1(&d)) || (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) continue;
        SystemInventory::Gpu g;
        g.name = trim(narrow(d.Description));
        g.vendor = d.VendorId == 0x10DE ? "NVIDIA" : d.VendorId == 0x1002 ? "AMD" : d.VendorId == 0x8086 ? "Intel" : "";
        g.vram = d.DedicatedVideoMemory;
        g.shared = d.SharedSystemMemory;
        LARGE_INTEGER umd{};
        if (SUCCEEDED(a->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umd))) g.driver = driverVersion(umd, d.VendorId);
        gpus.push_back(g);
    }
}

// SMBIOS: type 0 BIOS, 2 baseboard, 17 memory device.
void querySmbios(SystemInventory& inv) {
    const UINT size = GetSystemFirmwareTable('RSMB', 0, nullptr, 0);
    if (size < 8) return;
    std::vector<uint8_t> buf(size);
    if (GetSystemFirmwareTable('RSMB', 0, buf.data(), size) != size) return;
    const uint32_t len = *reinterpret_cast<const uint32_t*>(buf.data() + 4);
    const uint8_t* p = buf.data() + 8;
    const uint8_t* end = p + std::min<size_t>(len, size - 8);
    while (p + 4 <= end) {
        const uint8_t type = p[0], flen = p[1];
        if (flen < 4 || p + flen > end) break;
        // Strings follow the formatted area, each null terminated, the set ends with a double null.
        std::vector<std::string> strs;
        const uint8_t* s = p + flen;
        while (s < end && *s) {
            const char* cs = reinterpret_cast<const char*>(s);
            const size_t n = strnlen(cs, static_cast<size_t>(end - s));
            strs.emplace_back(trim(std::string(cs, n)));
            s += n + 1;
        }
        const uint8_t* next = s + 1;
        if (s == p + flen) next = s + 2;  // no strings: two nulls
        auto str = [&](int off) -> std::string {
            if (off >= flen) return {};
            const int idx = p[off];
            return idx >= 1 && idx <= static_cast<int>(strs.size()) ? strs[idx - 1] : std::string();
        };
        auto word = [&](int off) -> unsigned { return off + 1 < flen ? p[off] | (p[off + 1] << 8) : 0; };
        if (type == 0) {
            inv.board.biosVendor = str(0x04);
            inv.board.biosVersion = str(0x05);
            inv.board.biosDate = str(0x08);
        } else if (type == 2) {
            inv.board.maker = str(0x04);
            inv.board.product = str(0x05);
        } else if (type == 17 && flen >= 0x15) {
            unsigned sz = word(0x0C);
            uint64_t bytes = 0;
            if (sz == 0x7FFF && flen >= 0x20) bytes = static_cast<uint64_t>(*reinterpret_cast<const uint32_t*>(p + 0x1C)) << 20;
            else if (sz != 0 && sz != 0xFFFF) bytes = (sz & 0x8000) ? static_cast<uint64_t>(sz & 0x7FFF) << 10
                                                                    : static_cast<uint64_t>(sz) << 20;
            if (bytes > 0) {  // empty slots report 0
                SystemInventory::Memory::Module m;
                m.size = bytes;
                m.slot = str(0x10);
                const uint8_t t = p[0x12];
                m.type = t == 0x22 ? "DDR5" : t == 0x1A ? "DDR4" : t == 0x18 ? "DDR3" : t == 0x1E ? "LPDDR4" :
                         t == 0x23 ? "LPDDR5" : "";
                m.speed = static_cast<int>(word(0x15));
                m.maker = flen > 0x17 ? str(0x17) : std::string();
                m.part = flen > 0x1A ? str(0x1A) : std::string();
                m.configured = flen >= 0x22 ? static_cast<int>(word(0x20)) : 0;
                inv.memory.modules.push_back(m);
            }
        } else if (type == 127) {
            break;
        }
        p = next;
    }
}

void queryDisks(std::vector<SystemInventory::Disk>& disks) {
    for (int i = 0; i < 16; ++i) {
        wchar_t path[32];
        std::swprintf(path, 32, L"\\\\.\\PhysicalDrive%d", i);
        // No access rights needed for these queries (FILE_ANY_ACCESS).
        HANDLE h = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;
        SystemInventory::Disk d;
        STORAGE_PROPERTY_QUERY q{};
        q.PropertyId = StorageDeviceProperty;
        q.QueryType = PropertyStandardQuery;
        uint8_t out[1024] = {};
        DWORD got = 0;
        if (DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof(q), out, sizeof(out), &got, nullptr)) {
            const auto* desc = reinterpret_cast<const STORAGE_DEVICE_DESCRIPTOR*>(out);
            auto field = [&](DWORD off) {
                return off && off < got ? trim(std::string(reinterpret_cast<const char*>(out + off))) : std::string();
            };
            const std::string vendor = field(desc->VendorIdOffset), product = field(desc->ProductIdOffset);
            d.model = vendor.empty() || product.rfind(vendor, 0) == 0 ? product : vendor + " " + product;
            switch (desc->BusType) {
                case BusTypeNvme: d.bus = "NVMe"; break;
                case BusTypeSata: d.bus = "SATA"; break;
                case BusTypeUsb: d.bus = "USB"; break;
                case BusTypeSas: d.bus = "SAS"; break;
                case BusTypeRAID: d.bus = "RAID"; break;
                case BusTypeSd: d.bus = "SD"; break;
                default: break;
            }
        }
        q.PropertyId = StorageDeviceSeekPenaltyProperty;
        DEVICE_SEEK_PENALTY_DESCRIPTOR sp{};
        if (DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof(q), &sp, sizeof(sp), &got, nullptr))
            d.kind = sp.IncursSeekPenalty ? 0 : 1;
        DISK_GEOMETRY_EX geo{};
        if (DeviceIoControl(h, IOCTL_DISK_GET_DRIVE_GEOMETRY_EX, nullptr, 0, &geo, sizeof(geo), &got, nullptr))
            d.size = static_cast<uint64_t>(geo.DiskSize.QuadPart);
        CloseHandle(h);
        if (!d.model.empty() || d.size) disks.push_back(d);
    }
}

void queryMonitors(std::vector<SystemInventory::Monitor>& mons) {
    UINT32 np = 0, nm = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm) != ERROR_SUCCESS) return;
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(np);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(nm);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, paths.data(), &nm, modes.data(), nullptr) != ERROR_SUCCESS) return;
    for (UINT32 i = 0; i < np; ++i) {
        const auto& path = paths[i];
        SystemInventory::Monitor m;
        DISPLAYCONFIG_TARGET_DEVICE_NAME tn{};
        tn.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        tn.header.size = sizeof(tn);
        tn.header.adapterId = path.targetInfo.adapterId;
        tn.header.id = path.targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&tn.header) == ERROR_SUCCESS) m.name = trim(narrow(tn.monitorFriendlyDeviceName));
        if (m.name.empty()) m.name = "Monitör";
        const auto& rr = path.targetInfo.refreshRate;
        if (rr.Denominator) m.hz = static_cast<double>(rr.Numerator) / rr.Denominator;
        const UINT32 si = path.sourceInfo.modeInfoIdx;
        if (si < nm && modes[si].infoType == DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE) {
            const auto& sm = modes[si].sourceMode;
            m.width = static_cast<int>(sm.width);
            m.height = static_cast<int>(sm.height);
            m.primary = sm.position.x == 0 && sm.position.y == 0;
        }
        mons.push_back(m);
    }
    std::stable_sort(mons.begin(), mons.end(), [](const auto& a, const auto& b) { return a.primary > b.primary; });
}

}  // namespace

SystemInventory querySystemInventory() {
    SystemInventory inv;
    queryOs(inv.os);
    queryCpu(inv.cpu);
    queryGpus(inv.gpus);
    MEMORYSTATUSEX ms{sizeof(ms)};
    if (GlobalMemoryStatusEx(&ms)) {
        inv.memory.total = ms.ullTotalPhys;
        inv.memory.available = ms.ullAvailPhys;
    }
    querySmbios(inv);
    queryDisks(inv.disks);
    queryMonitors(inv.monitors);
    return inv;
}
#else
SystemInventory querySystemInventory() { return {}; }
#endif

}  // namespace gfg::app

#pragma once
// The PC's parts for the GUI's Sistem page: processor, graphics cards, memory modules, motherboard / BIOS, disks,
// monitors and Windows. Read with documented Windows APIs only (registry, SMBIOS firmware table, storage queries,
// display configuration, DXGI); no administrator rights needed. Unknown fields stay empty.

#include <cstdint>
#include <string>
#include <vector>

namespace gfg::app {

struct SystemInventory {
    struct Os {
        std::string name;     // "Windows 11 Pro"
        std::string version;  // "25H2"
        std::string build;    // "26300.1234"
    } os;
    struct Cpu {
        std::string name, vendor;
        int cores = 0, threads = 0, mhz = 0;
    } cpu;
    struct Gpu {
        std::string name, vendor, driver;
        uint64_t vram = 0, shared = 0;
    };
    std::vector<Gpu> gpus;
    struct Memory {
        uint64_t total = 0, available = 0;
        struct Module {
            std::string slot, maker, part, type;
            uint64_t size = 0;
            int speed = 0, configured = 0;  // MT/s
        };
        std::vector<Module> modules;
    } memory;
    struct Board {
        std::string maker, product, biosVendor, biosVersion, biosDate;
    } board;
    struct Disk {
        std::string model, bus;
        uint64_t size = 0;
        int kind = -1;  // -1 unknown, 0 HDD, 1 SSD
    };
    std::vector<Disk> disks;
    struct Monitor {
        std::string name;
        int width = 0, height = 0;
        double hz = 0;
        bool primary = false;
    };
    std::vector<Monitor> monitors;
};

SystemInventory querySystemInventory();

}  // namespace gfg::app

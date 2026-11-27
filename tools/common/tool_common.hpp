#pragma once
// Small helpers shared by the GarlyFG tools (argument parsing, tables, console setup).

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#endif

#include "garlyfg/garlyfg.hpp"

namespace tools {

inline void initConsole() {
#if defined(_WIN32)
    SetConsoleOutputCP(CP_UTF8);
#endif
    std::setvbuf(stdout, nullptr, _IOFBF, 1 << 16);
}

class Args {
public:
    Args(int argc, char** argv) {
        for (int i = 1; i < argc; ++i) {
            std::string a = argv[i];
            if (a.rfind("--", 0) == 0) {
                const std::string key = a.substr(2);
                if (i + 1 < argc && std::string(argv[i + 1]).rfind("--", 0) != 0) values_[key] = argv[++i];
                else values_[key] = "";
            } else if (a.size() == 2 && a[0] == '-') {
                const std::string key(1, a[1]);
                if (i + 1 < argc) values_[key] = argv[++i];
            } else {
                positional_.push_back(a);
            }
        }
    }
    bool has(const std::string& k) const { return values_.count(k) != 0; }
    std::string get(const std::string& k, const std::string& def = "") const {
        auto it = values_.find(k);
        return it == values_.end() ? def : it->second;
    }
    int getInt(const std::string& k, int def) const { return has(k) ? std::atoi(get(k).c_str()) : def; }
    double getDouble(const std::string& k, double def) const { return has(k) ? std::atof(get(k).c_str()) : def; }
    const std::vector<std::string>& positional() const { return positional_; }

private:
    std::map<std::string, std::string> values_;
    std::vector<std::string> positional_;
};

inline std::vector<std::string> split(const std::string& s, char sep = ',') {
    std::vector<std::string> out;
    std::stringstream ss(s);
    std::string item;
    while (std::getline(ss, item, sep))
        if (!item.empty()) out.push_back(item);
    return out;
}

inline std::vector<int> parseIntList(const std::string& s, std::vector<int> def) {
    if (s.empty()) return def;
    std::vector<int> v;
    for (auto& p : split(s)) v.push_back(std::atoi(p.c_str()));
    return v;
}

struct Resolution {
    int w, h;
};

inline std::vector<Resolution> parseResList(const std::string& s, std::vector<Resolution> def) {
    if (s.empty()) return def;
    std::vector<Resolution> v;
    for (auto& p : split(s)) {
        Resolution r{0, 0};
        if (p == "720p") r = {1280, 720};
        else if (p == "1080p") r = {1920, 1080};
        else if (p == "1440p") r = {2560, 1440};
        else if (p == "4k" || p == "2160p") r = {3840, 2160};
        else std::sscanf(p.c_str(), "%dx%d", &r.w, &r.h);
        if (r.w > 0 && r.h > 0) v.push_back(r);
    }
    return v;
}

// "all" -> every compiled backend; otherwise a comma separated list.
inline std::vector<gfg::BackendType> parseBackends(const std::string& s) {
    std::vector<gfg::BackendType> v;
    if (s.empty() || s == "all") return gfg::compiledBackends();
    for (auto& p : split(s)) {
        gfg::BackendType b;
        if (gfg::parseBackend(p, b)) v.push_back(b);
    }
    return v;
}

inline int parseAdapter(const Args& a) {
    if (!a.has("adapter")) return gfg::kAdapterAuto;
    const std::string v = a.get("adapter");
    return v == "warp" ? gfg::kAdapterWarp : std::atoi(v.c_str());
}

// Simple aligned text table.
class Table {
public:
    explicit Table(std::vector<std::string> header) : header_(std::move(header)) {}
    void add(std::vector<std::string> row) { rows_.push_back(std::move(row)); }
    void print() const {
        std::vector<size_t> w(header_.size(), 0);
        auto width = [](const std::string& s) {
            size_t n = 0;
            for (unsigned char c : s) n += (c & 0xC0) != 0x80;
            return n;
        };
        for (size_t i = 0; i < header_.size(); ++i) w[i] = width(header_[i]);
        for (auto& r : rows_)
            for (size_t i = 0; i < r.size() && i < w.size(); ++i) w[i] = std::max(w[i], width(r[i]));
        auto line = [&](const std::vector<std::string>& r) {
            for (size_t i = 0; i < w.size(); ++i) {
                const std::string& c = i < r.size() ? r[i] : std::string();
                std::printf(" %s%s │", c.c_str(), std::string(w[i] - width(c), ' ').c_str());
            }
            std::printf("\n");
        };
        line(header_);
        for (size_t i = 0; i < w.size(); ++i) {
            std::string dash;
            for (size_t k = 0; k < w[i] + 2; ++k) dash += "─";
            std::printf("%s┼", dash.c_str());
        }
        std::printf("\n");
        for (auto& r : rows_) line(r);
        std::fflush(stdout);
    }

private:
    std::vector<std::string> header_;
    std::vector<std::vector<std::string>> rows_;
};

inline std::string f2(double v, const char* fmt = "%.2f") {
    char b[64];
    std::snprintf(b, sizeof(b), fmt, v);
    return b;
}

}  // namespace tools

// fg_ab - interleaved A/B comparison of two command lines.
//
//   fg_ab --a "eski\fg_bench.exe --backend d3d11 --res 1080p --machine" --b "build\bin\fg_bench.exe ..." --runs 5
//
// Runs A, B, A, B, ... so background load (a running game, boost clocks) hits both equally, collects
// every `key=value` number from lines starting with "result" and reports median / min / max per key
// and the B vs A change. Use with fg_bench --machine or fg_latency.

#include <algorithm>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "tool_common.hpp"

namespace {

using Samples = std::map<std::string, std::vector<double>>;

bool runOnce(std::string cmd, Samples& out) {
    // cmd.exe does not accept forward slashes in the program path: normalize the first token.
    const size_t firstSpace = cmd.find(' ');
    for (size_t i = 0; i < cmd.size() && i < firstSpace; ++i)
        if (cmd[i] == '/') cmd[i] = '\\';
#if defined(_WIN32)
    std::FILE* p = _popen(cmd.c_str(), "r");
#else
    std::FILE* p = popen(cmd.c_str(), "r");
#endif
    if (!p) return false;
    char line[4096];
    while (std::fgets(line, sizeof(line), p)) {
        std::string s(line);
        if (s.rfind("result", 0) != 0) continue;
        size_t pos = 0;
        while ((pos = s.find('=', pos)) != std::string::npos) {
            size_t ks = s.rfind(' ', pos);
            ks = (ks == std::string::npos) ? 0 : ks + 1;
            const std::string key = s.substr(ks, pos - ks);
            char* end = nullptr;
            const double v = std::strtod(s.c_str() + pos + 1, &end);
            if (end != s.c_str() + pos + 1) out[key].push_back(v);
            ++pos;
        }
    }
#if defined(_WIN32)
    return _pclose(p) == 0;
#else
    return pclose(p) == 0;
#endif
}

double median(std::vector<double> v) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}

}  // namespace

int main(int argc, char** argv) {
    tools::initConsole();
    tools::Args args(argc, argv);
    if (args.has("help") || !args.has("a") || !args.has("b")) {
        std::printf("fg_ab --a \"KOMUT\" --b \"KOMUT\" [--runs 5]\n"
                    "  Komut çıktısındaki 'result anahtar=değer' satırlarını dönüşümlü çalıştırarak karşılaştırır.\n");
        return args.has("help") ? 0 : 2;
    }
    const int runs = std::max(1, args.getInt("runs", 5));
    Samples a, b;
    for (int i = 0; i < runs; ++i) {
        std::printf("çalıştırma %d/%d...\n", i + 1, runs);
        std::fflush(stdout);
        if (!runOnce(args.get("a"), a) || !runOnce(args.get("b"), b)) {
            std::fprintf(stderr, "HATA: komut başarısız oldu\n");
            return 1;
        }
    }
    tools::Table table({"Anahtar", "A medyan", "A min–maks", "B medyan", "B min–maks", "Değişim"});
    for (const auto& [key, va] : a) {
        auto it = b.find(key);
        if (it == b.end()) continue;
        const auto& vb = it->second;
        const double ma = median(va), mb = median(vb);
        const auto [aMin, aMax] = std::minmax_element(va.begin(), va.end());
        const auto [bMin, bMax] = std::minmax_element(vb.begin(), vb.end());
        table.add({key, tools::f2(ma, "%.3f"), tools::f2(*aMin, "%.2f") + "–" + tools::f2(*aMax, "%.2f"),
                   tools::f2(mb, "%.3f"), tools::f2(*bMin, "%.2f") + "–" + tools::f2(*bMax, "%.2f"),
                   ma != 0 ? tools::f2((mb - ma) / ma * 100.0, "%+.1f%%") : "-"});
    }
    table.print();
    return 0;
}

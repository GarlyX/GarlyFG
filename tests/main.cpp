#include "test_framework.hpp"

#include <string>

// fg_unit_tests [--filter TEXT] [--exclude TEXT]: run only / skip the cases whose name contains TEXT
// (ctest: "unit" runs the fast cases, "unit_gpu" the slow D3D11 / game3d ones).
int main(int argc, char** argv) {
    std::string filter, exclude;
    for (int i = 1; i + 1 < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--filter") filter = argv[++i];
        else if (a == "--exclude") exclude = argv[++i];
    }
    return gfg::test::runAll(filter, exclude);
}

#pragma once

#include <cmath>
#include <exception>
#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace gfg::test {

struct Failure : std::exception {
    explicit Failure(std::string message) : message(std::move(message)) {}
    const char* what() const noexcept override { return message.c_str(); }
    std::string message;
};

struct Case {
    std::string name;
    std::function<void()> run;
};

inline std::vector<Case>& cases() {
    static std::vector<Case> all;
    return all;
}

struct Register {
    Register(const char* name, std::function<void()> run) { cases().push_back({name, std::move(run)}); }
};

[[noreturn]] inline void fail(const char* file, int line, const std::string& message) {
    std::ostringstream out;
    out << file << ':' << line << ": " << message;
    throw Failure(out.str());
}

inline int runAll() {
    int failed = 0;
    for (const auto& c : cases()) {
        try {
            c.run();
            std::cout << "[GECTI] " << c.name << '\n';
        } catch (const std::exception& e) {
            ++failed;
            std::cerr << "[HATA] " << c.name << ": " << e.what() << '\n';
        } catch (...) {
            ++failed;
            std::cerr << "[HATA] " << c.name << ": bilinmeyen istisna\n";
        }
    }
    std::cout << cases().size() << " test, " << failed << " hata\n";
    return failed == 0 ? 0 : 1;
}

}  // namespace gfg::test

#define GFG_TEST_CONCAT_INNER(a, b) a##b
#define GFG_TEST_CONCAT(a, b) GFG_TEST_CONCAT_INNER(a, b)
#define GFG_TEST_IMPL(name, id) \
    static void GFG_TEST_CONCAT(test_, id)(); \
    static ::gfg::test::Register GFG_TEST_CONCAT(register_, id)(name, GFG_TEST_CONCAT(test_, id)); \
    static void GFG_TEST_CONCAT(test_, id)()
#define GFG_TEST(name) GFG_TEST_IMPL(name, __COUNTER__)

#define GFG_CHECK(expr) \
    do { if (!(expr)) ::gfg::test::fail(__FILE__, __LINE__, "Kontrol başarısız: " #expr); } while (false)

#define GFG_CHECK_NEAR(actual, expected, epsilon) \
    do { \
        const double gfg_a = static_cast<double>(actual); \
        const double gfg_e = static_cast<double>(expected); \
        if (!(std::fabs(gfg_a - gfg_e) <= static_cast<double>(epsilon))) { \
            ::gfg::test::fail(__FILE__, __LINE__, std::string("Yakınlık başarısız: ") + std::to_string(gfg_a) + \
                                                  " != " + std::to_string(gfg_e)); \
        } \
    } while (false)

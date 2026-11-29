#pragma once
// A deliberately tiny test harness: no dependency to fetch, builds everywhere.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace check {

// The character the tests play as. Log lines name the player who's logging ("You healed Brannock",
// "My leader is Brannock"); tests write {me} there. It's EQB_TEST_CHARACTER from the environment,
// else CHARACTER= in .eqb-test.env at the source root (git-ignored: run the suite as your own
// character without committing its name), else Brannock.
inline const std::string& me() {
    static const std::string name = [] {
        if (const char* e = std::getenv("EQB_TEST_CHARACTER"); e && *e) return std::string(e);
#ifdef EQB_SOURCE_DIR
        std::ifstream f(std::string(EQB_SOURCE_DIR) + "/.eqb-test.env");
        for (std::string l; std::getline(f, l);) {
            while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
            if (l.rfind("CHARACTER=", 0) == 0 && l.size() > 10) return l.substr(10);
        }
#endif
        return std::string("Brannock");
    }();
    return name;
}
// `text` with every {me} replaced by me().
inline std::string withMe(std::string_view text) {
    std::string s(text);
    for (size_t p; (p = s.find("{me}")) != std::string::npos;) s.replace(p, 4, me());
    return s;
}

struct Case {
    const char* name;
    std::function<void()> fn;
};

inline std::vector<Case>& registry() {
    static std::vector<Case> r;
    return r;
}
inline int& failures() {
    static int f = 0;
    return f;
}

struct Reg {
    Reg(const char* n, std::function<void()> f) { registry().push_back({n, std::move(f)}); }
};

inline void fail(const char* file, int line, const std::string& msg) {
    std::fprintf(stderr, "  %s:%d: %s\n", file, line, msg.c_str());
    ++failures();
}

}  // namespace check

#define CHECK_CAT2(a, b) a##b
#define CHECK_CAT(a, b) CHECK_CAT2(a, b)
#define TEST(name)                                                              \
    static void CHECK_CAT(test_, name)();                                       \
    static check::Reg CHECK_CAT(reg_, name)(#name, CHECK_CAT(test_, name));     \
    static void CHECK_CAT(test_, name)()

#define CHECK(cond) \
    do { if (!(cond)) check::fail(__FILE__, __LINE__, "CHECK(" #cond ")"); } while (0)

#define CHECK_EQ(a, b)                                                                              \
    do {                                                                                            \
        const auto va_ = (a); /* copies: a reference could outlive a temporary, as in v()[0].x */  \
        const auto vb_ = (b);                                                                       \
        if (!(va_ == vb_))                                                                          \
            check::fail(__FILE__, __LINE__, std::string("CHECK_EQ(" #a ", " #b ") got '") +         \
                                                check::str(va_) + "' vs '" + check::str(vb_) + "'"); \
    } while (0)

namespace check {
inline std::string str(std::string_view v) { return std::string(v); }
inline std::string str(const std::string& v) { return v; }
inline std::string str(const char* v) { return v; }
template <class T>
std::string str(const T& v) {
    if constexpr (std::is_enum_v<T>) return std::to_string(static_cast<int>(v));
    else return std::to_string(v);
}
}  // namespace check

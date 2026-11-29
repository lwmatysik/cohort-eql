#include "core/Respawn.h"

#include <cstdlib>
#include <string>

namespace eqb {

namespace {

bool digit(char c) { return c >= '0' && c <= '9'; }
bool alpha(char c) { return c >= 'a' && c <= 'z'; }

// Seconds per unit word, 0 if it isn't one.
int64_t unitSecs(std::string_view w) {
    auto any = [&](std::initializer_list<std::string_view> l) {
        for (auto x : l)
            if (w == x) return true;
        return false;
    };
    if (any({"s", "sec", "secs", "second", "seconds"})) return 1;
    if (any({"m", "min", "mins", "minute", "minutes"})) return 60;
    if (any({"h", "hr", "hrs", "hour", "hours"})) return 3600;
    if (any({"d", "day", "days"})) return 86400;
    if (any({"w", "wk", "week", "weeks"})) return 7 * 86400;
    if (any({"tick", "ticks"})) return 6;
    return 0;
}

struct Scan {
    std::string_view s;
    size_t i = 0;
    void spaces() {
        while (i < s.size() && (s[i] == ' ' || s[i] == '~' || s[i] == '\t')) ++i;
    }
    bool number(double& v) {
        spaces();
        size_t j = i;
        while (j < s.size() && (digit(s[j]) || s[j] == '.')) ++j;
        if (j == i || !digit(s[i])) return false;
        v = std::atof(std::string(s.substr(i, j - i)).c_str());
        i = j;
        if (i < s.size() && s[i] == '+') ++i;  // "27+ min": at least
        return true;
    }
    std::string_view word() {
        spaces();
        size_t j = i;
        while (j < s.size() && alpha(s[j])) ++j;
        std::string_view w = s.substr(i, j - i);
        i = j;
        return w;
    }
};

// A duration at the start of `s`: "6:40", "1:02:03", "6 min 40 sec", "18-24 hours" (range: lo, hi).
bool duration(std::string_view s, double& lo, double& hi) {
    Scan sc{s};
    sc.spaces();
    // Clock form: m:ss or h:mm:ss.
    {
        size_t j = sc.i;
        int parts[3] = {0, 0, 0};
        int n = 0;
        while (n < 3) {
            size_t k = j;
            while (k < s.size() && digit(s[k])) ++k;
            if (k == j) break;
            parts[n++] = std::atoi(std::string(s.substr(j, k - j)).c_str());
            j = k;
            if (j < s.size() && s[j] == ':') ++j;
            else break;
        }
        if (n >= 2) {
            lo = hi = n == 2 ? parts[0] * 60.0 + parts[1] : parts[0] * 3600.0 + parts[1] * 60.0 + parts[2];
            return lo > 0;
        }
    }
    double total = 0, totalHi = 0;
    bool any = false;
    while (true) {
        const size_t mark = sc.i;
        double v;
        if (!sc.number(v)) {
            sc.i = mark;
            break;
        }
        double v2 = v;
        // A range: "18-24 hours", "18 to 24 hours".
        {
            const size_t m2 = sc.i;
            sc.spaces();
            bool dash = sc.i < s.size() && s[sc.i] == '-';
            if (dash) ++sc.i;
            else if (sc.word() != "to") sc.i = m2;
            if (sc.i != m2) {
                double w;
                if (sc.number(w) && w > v) v2 = w;
                else sc.i = m2;
            }
        }
        // "3hours" has no space; word() starts right where the number ended.
        const int64_t u = unitSecs(sc.word());
        if (u == 0) {
            sc.i = mark;
            break;
        }
        total += v * static_cast<double>(u);
        totalHi += v2 * static_cast<double>(u);
        any = true;
        // "6 min 40 sec", "10 minutes and 30 seconds", "1 hour, 30 minutes"
        sc.spaces();
        if (sc.i < s.size() && s[sc.i] == ',') ++sc.i;
        const size_t m4 = sc.i;
        if (sc.word() != "and") sc.i = m4;
    }
    lo = total;
    hi = totalHi;
    return any && total > 0;
}

}  // namespace

std::optional<RespawnTime> parseRespawn(std::string_view text) {
    std::string s(text);
    for (char& c : s) c = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    for (size_t q; (q = s.find("(?)")) != std::string::npos;) s.erase(q, 3);  // "8(?) hours"
    // The first number starts the time ("Every 72 hours", "Skyshrine: 3hours").
    size_t at = 0;
    while (at < s.size() && !digit(s[at])) ++at;
    if (at == s.size()) return std::nullopt;
    double lo, hi;
    if (!duration(std::string_view(s).substr(at), lo, hi)) return std::nullopt;
    RespawnTime r;
    r.secs = static_cast<int64_t>((lo + hi) / 2);
    r.variance = static_cast<int64_t>((hi - lo) / 2);
    // "+/- 8 hours", "-/+ 8 hours", "+- 8 hours", "± 8 hours", "(+/- 8 Hours Variance)"
    for (const char* mark : {"+/-", "-/+", "+-", "\xC2\xB1"}) {
        const size_t v = s.find(mark, at);
        if (v == std::string::npos) continue;
        size_t from = v + std::string_view(mark).size();
        while (from < s.size() && !digit(s[from]) && s[from] != '(' && from - v < 8) ++from;
        double vlo, vhi;
        if (duration(std::string_view(s).substr(from), vlo, vhi)) r.variance = static_cast<int64_t>(vhi);
        break;
    }
    return r;
}

std::optional<int64_t> parseDuration(std::string_view text) {
    std::string s(text);
    for (char& c : s) c = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    // Level-scaled: "1 ticks @l1 to 5 ticks @l5" - the top of the range.
    if (const size_t to = s.rfind(" to "); to != std::string::npos && s.find('@') != std::string::npos) s.erase(0, to + 4);
    if (s.find("permanent") != std::string::npos || s.find("instant") != std::string::npos) return std::nullopt;
    size_t at = 0;
    while (at < s.size() && !digit(s[at])) ++at;
    double lo, hi;
    if (at == s.size() || !duration(std::string_view(s).substr(at), lo, hi) || hi < 1) return std::nullopt;
    return static_cast<int64_t>(hi);
}

}  // namespace eqb

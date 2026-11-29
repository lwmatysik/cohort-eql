#pragma once
// Small string_view helpers used by the hand-written parser. ASCII-only on purpose:
// EverQuest logs are ASCII, and every comparison here must be cheap.

#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace eqb {

using sv = std::string_view;

// Hash containers keyed by std::string that can be looked up by string_view without building a
// std::string first (C++20 heterogeneous lookup): find/count/contains take a string_view.
struct StrHash {
    using is_transparent = void;
    size_t operator()(std::string_view s) const noexcept { return std::hash<std::string_view>{}(s); }
};
template <class V>
using StrMap = std::unordered_map<std::string, V, StrHash, std::equal_to<>>;
using StrSet = std::unordered_set<std::string, StrHash, std::equal_to<>>;

inline bool startsWith(sv s, sv p) { return s.size() >= p.size() && s.compare(0, p.size(), p) == 0; }
inline bool endsWith(sv s, sv p) { return s.size() >= p.size() && s.compare(s.size() - p.size(), p.size(), p) == 0; }

inline bool eatPrefix(sv& s, sv p) {
    if (!startsWith(s, p)) return false;
    s.remove_prefix(p.size());
    return true;
}
inline bool eatSuffix(sv& s, sv p) {
    if (!endsWith(s, p)) return false;
    s.remove_suffix(p.size());
    return true;
}

inline char lower(char c) { return (c >= 'A' && c <= 'Z') ? char(c - 'A' + 'a') : c; }

inline bool ieq(sv a, sv b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (lower(a[i]) != lower(b[i])) return false;
    return true;
}
inline bool istartsWith(sv s, sv p) { return s.size() >= p.size() && ieq(s.substr(0, p.size()), p); }
// Case-insensitive (ASCII) substring test; an empty needle matches everything.
inline bool icontains(sv hay, sv needle) {
    if (needle.empty()) return true;
    if (needle.size() > hay.size()) return false;
    for (size_t i = 0, last = hay.size() - needle.size(); i <= last; ++i)
        if (lower(hay[i]) == lower(needle[0]) && ieq(hay.substr(i, needle.size()), needle)) return true;
    return false;
}

inline bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
inline sv trim(sv s) {
    while (!s.empty() && isSpace(s.front())) s.remove_prefix(1);
    while (!s.empty() && isSpace(s.back())) s.remove_suffix(1);
    return s;
}

inline bool isDigit(char c) { return c >= '0' && c <= '9'; }

// Parse a non-negative integer, allowing thousands separators ("1,234"). Whole string must be digits.
inline bool toInt(sv s, int64_t& out) {
    if (s.empty()) return false;
    int64_t v = 0;
    bool any = false;
    for (char c : s) {
        if (isDigit(c)) {
            v = v * 10 + (c - '0');
            any = true;
        } else if (c != ',') {
            return false;
        }
    }
    out = v;
    return any;
}

// Substring search. Our needles mostly start with a space, the worst case for sv::find (it
// memchr()s for the first char, then memcmp()s at every hit: twice per word of the line); glibc's
// memmem is SIMD and ~3x faster on real log lines.
inline size_t findStr(sv h, sv n) {
#if defined(__GLIBC__)
    const void* p = memmem(h.data(), h.size(), n.data(), n.size());
    return p ? static_cast<size_t>(static_cast<const char*>(p) - h.data()) : sv::npos;
#else
    return h.find(n);
#endif
}
inline bool contains(sv h, sv n) { return findStr(h, n) != sv::npos; }

// Split `s` at the first occurrence of `sep`. Returns false if not found.
inline bool splitFirst(sv s, sv sep, sv& left, sv& right) {
    size_t p = findStr(s, sep);
    if (p == sv::npos) return false;
    left = s.substr(0, p);
    right = s.substr(p + sep.size());
    return true;
}
inline bool splitLast(sv s, sv sep, sv& left, sv& right) {
    size_t p = s.rfind(sep);
    if (p == sv::npos) return false;
    left = s.substr(0, p);
    right = s.substr(p + sep.size());
    return true;
}

}  // namespace eqb

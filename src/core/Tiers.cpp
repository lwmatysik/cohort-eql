#include "core/Tiers.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <utility>

namespace eqb::tiers {

int64_t stat(int64_t base, int n) {
    if (n <= 0 || base == 0) return base;
    const int64_t mag = base < 0 ? -base : base;
    const int64_t step = std::max<int64_t>(n, mag * n / 10);
    if (base > 0) return base + step;
    return std::min<int64_t>(0, base + step);  // a cost shrinks toward zero, never past it
}

int64_t weaponDamage(int64_t base, int n) { return n <= 0 ? base : base + base * n * 10 / 100; }

double weight(double base, int n) {
    if (n <= 0) return base;
    // In tenths of a stone: nine percent of the base for each tier, the amount rounded down.
    const int64_t tenths = std::llround(base * 10);
    return std::max(0.1, static_cast<double>(tenths - tenths * 9 * n / 100) / 10.0);
}

namespace {
std::string upper(std::string_view s) {
    std::string u(s);
    for (char& c : u) c = (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
    return u;
}
}  // namespace

bool scales(std::string_view key) {
    const std::string k = upper(key);
    for (std::string_view s : {"AC", "STR", "STA", "AGI", "DEX", "WIS", "INT", "CHA", "HP", "MANA", "ENDURANCE", "ENDUR", "DMG", "HASTE"})
        if (k == s) return true;
    return k.rfind("SV ", 0) == 0;  // resists
}

bool number(std::string_view v, int64_t& out) {
    size_t i = 0;
    while (i < v.size() && v[i] == ' ') ++i;
    bool neg = false;
    if (i < v.size() && (v[i] == '+' || v[i] == '-')) neg = v[i++] == '-';
    const size_t start = i;
    int64_t n = 0;
    while (i < v.size() && v[i] >= '0' && v[i] <= '9') n = n * 10 + (v[i++] - '0');
    if (i == start) return false;
    out = neg ? -n : n;
    return true;
}

std::string scaled(std::string_view key, std::string_view value, int n) {
    int64_t base;
    if (n <= 0 || !scales(key) || !number(value, base)) return std::string(value);
    int64_t v;
    const std::string k = upper(key);
    if (k == "DMG") v = weaponDamage(base, n);
    else if (k == "HASTE") v = base + n;
    else v = stat(base, n);
    // Keep the page's way of writing it: a "+" if it had one (or the value is now positive with a sign before), "%" after.
    const bool plus = !value.empty() && (value.front() == '+' || value.front() == '-');
    std::string out = (plus && v >= 0 ? "+" : "") + std::to_string(v);
    size_t end = 0;
    while (end < value.size() && (value[end] == ' ' || value[end] == '+' || value[end] == '-' || (value[end] >= '0' && value[end] <= '9'))) ++end;
    out += std::string(value.substr(end));  // "%", " (25 max)"...
    return out;
}

std::string scaledText(std::string_view text, int n, bool showBase) {
    if (n <= 0) return std::string(text);
    std::string out;
    out.reserve(text.size() + 32);
    size_t i = 0;
    while (i < text.size()) {
        const size_t colon = text.find(": ", i);
        if (colon == std::string_view::npos) {
            out.append(text.substr(i));
            break;
        }
        // The key: the words before the colon, back to the previous value or line start
        // ("STR", "SV FIRE", "Atk Delay").
        size_t ks = colon;
        while (ks > i && text[ks - 1] != '\n' && !(text[ks - 1] == ' ' && ks >= 2 && text[ks - 2] >= '0' && text[ks - 2] <= '9') &&
               !(text[ks - 1] == ' ' && ks >= 2 && text[ks - 2] == '%'))
            --ks;
        std::string_view key = text.substr(ks, colon - ks);
        while (!key.empty() && key.front() == ' ') key.remove_prefix(1);
        size_t ve = colon + 2;
        while (ve < text.size() && text[ve] != ' ' && text[ve] != '\n') ++ve;
        const std::string_view value = text.substr(colon + 2, ve - colon - 2);
        out.append(text.substr(i, colon + 2 - i));
        if (upper(key) == "WT") {  // weight: lighter with each tier
            const double w = std::atof(std::string(value).c_str());
            char buf[32];
            std::snprintf(buf, sizeof buf, "%.1f", weight(w, n));
            out += buf;
            if (showBase && std::string(buf) != value) out += " (" + std::string(value) + ")";
        } else {
            const std::string v = scaled(key, value, n);
            out += v;
            if (showBase && v != value) out += " (" + std::string(value) + ")";
        }
        i = ve;
    }
    return out;
}

std::vector<std::pair<std::string, int64_t>> statValues(std::string_view text, int n) {
    std::vector<std::pair<std::string, int64_t>> out;
    const std::string t = scaledText(text, n, false);
    std::string_view s = t;
    for (size_t i = 0; (i = s.find(": ", i)) != std::string_view::npos; i += 2) {
        size_t ks = i;
        while (ks > 0 && s[ks - 1] != '\n' && !(s[ks - 1] == ' ' && ks >= 2 && ((s[ks - 2] >= '0' && s[ks - 2] <= '9') || s[ks - 2] == '%')))
            --ks;
        std::string_view key = s.substr(ks, i - ks);
        while (!key.empty() && key.front() == ' ') key.remove_prefix(1);
        if (const size_t sp = key.rfind(' '); sp != std::string_view::npos && !scales(key)) key = key.substr(sp + 1);  // "SMALL WT"
        int64_t v;
        if (scales(key) && number(s.substr(i + 2), v)) out.emplace_back(upper(key), v);
    }
    return out;
}

std::string socketsOpen(int n) {
    std::string s;
    for (auto [tier, name] : {std::pair{1, "focus"}, {2, "click"}, {3, "worn"}, {4, "proc"}})
        if (n >= tier) s += (s.empty() ? "" : ", ") + std::string(name);
    return s;
}

}  // namespace eqb::tiers

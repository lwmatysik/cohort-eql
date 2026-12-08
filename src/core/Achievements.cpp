#include "core/Achievements.h"

#include <algorithm>
#include <charconv>

namespace eqb {

namespace {
std::string_view trimmed(std::string_view s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == ' ')) s.remove_suffix(1);
    while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
    return s;
}

std::vector<std::string_view> fields(std::string_view line) {
    std::vector<std::string_view> out;
    size_t from = 0;
    for (size_t i = 0; i <= line.size(); ++i)
        if (i == line.size() || line[i] == '\t') {
            out.push_back(line.substr(from, i - from));
            from = i + 1;
        }
    return out;
}

bool state(std::string_view f, Achievements::State* s) {
    if (f == "C") return *s = Achievements::State::Done, true;
    if (f == "I") return *s = Achievements::State::Open, true;
    if (f == "L") return *s = Achievements::State::Locked, true;
    return false;
}

// "2167/10000" -> 2167, 10000.
bool progress(std::string_view f, int64_t* have, int64_t* need) {
    const size_t slash = f.find('/');
    if (slash == std::string_view::npos) return false;
    const auto a = f.substr(0, slash), b = f.substr(slash + 1);
    int64_t x = 0, y = 0;
    if (std::from_chars(a.data(), a.data() + a.size(), x).ptr != a.data() + a.size()) return false;
    if (std::from_chars(b.data(), b.data() + b.size(), y).ptr != b.data() + b.size()) return false;
    *have = x, *need = y;
    return true;
}
}  // namespace

int Achievements::Category::done() const {
    return static_cast<int>(std::count_if(list.begin(), list.end(), [](const Achievement& a) { return a.state == State::Done; }));
}

int Achievements::total() const {
    int n = 0;
    for (const auto& c : categories) n += static_cast<int>(c.list.size());
    return n;
}

int Achievements::done() const {
    int n = 0;
    for (const auto& c : categories) n += c.done();
    return n;
}

int applyEarned(Achievements& a, const std::vector<std::string>& earned, const std::string& newCategory) {
    int n = 0;
    std::vector<std::string> unknown;
    for (const std::string& name : earned) {
        bool found = false;
        for (auto& cat : a.categories)
            for (auto& ach : cat.list) {
                if (ach.name != name) continue;
                found = true;
                if (ach.state == Achievements::State::Done) continue;
                ach.state = Achievements::State::Done;
                for (auto& o : ach.objectives) {
                    o.state = Achievements::State::Done;
                    if (o.need > 0) o.have = o.need;
                }
                ++n;
            }
        if (!found && std::find(unknown.begin(), unknown.end(), name) == unknown.end()) unknown.push_back(name);
    }
    if (!unknown.empty()) {
        Achievements::Category cat{newCategory, {}};
        for (auto& name : unknown) cat.list.push_back({std::move(name), Achievements::State::Done, {}});
        n += static_cast<int>(cat.list.size());
        a.categories.insert(a.categories.begin(), std::move(cat));
    }
    return n;
}

Achievements parseAchievements(std::string_view text) {
    Achievements out;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string_view::npos) end = text.size();
        std::string_view line = text.substr(at, end - at);
        at = end + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.remove_suffix(1);
        if (trimmed(line).empty()) continue;
        const auto f = fields(line);
        Achievements::State st{};
        if (f.size() == 1 || !state(f[0], &st)) {  // a category
            out.categories.push_back({std::string(trimmed(line)), {}});
            continue;
        }
        if (out.categories.empty()) out.categories.push_back({"", {}});
        auto& cat = out.categories.back();
        if (f.size() >= 3 && f[1].empty()) {  // an objective of the last achievement
            if (cat.list.empty()) continue;
            Achievements::Objective o;
            o.text = std::string(trimmed(f[2]));
            o.state = st;
            if (f.size() >= 4) progress(trimmed(f[3]), &o.have, &o.need);
            cat.list.back().objectives.push_back(std::move(o));
            continue;
        }
        const std::string_view name = trimmed(f[1]);
        if (name.empty()) continue;
        cat.list.push_back({std::string(name), st, {}});
    }
    return out;
}

}  // namespace eqb

#include "core/SpellChoice.h"

#include <algorithm>

#include "core/Text.h"

namespace eqb {

int spellLevelFor(std::string_view classes, std::string_view className) {
    sv rest = classes;
    while (!rest.empty()) {
        const size_t semi = rest.find(';');
        sv part = trim(rest.substr(0, semi));
        rest = semi == sv::npos ? sv{} : rest.substr(semi + 1);
        sv name, level;
        if (!splitFirst(part, " - Level ", name, level) || !ieq(trim(name), className)) continue;
        size_t n = 0;
        while (n < level.size() && isDigit(level[n])) ++n;
        int64_t v = 0;
        if (n > 0 && toInt(level.substr(0, n), v)) return static_cast<int>(v);
    }
    return -1;
}

int likeliestSpell(const std::vector<SpellCandidate>& candidates, const std::vector<std::string>& classNames, int level,
                   const std::set<std::string>& used, const std::set<std::string>& owned) {
    int best = -1, bestLevel = -1, bestRank = -1;
    for (size_t i = 0; i < candidates.size(); ++i) {
        int at = -1;  // the lowest level any of your classes gets it at
        for (const std::string& c : classNames) {
            const int l = spellLevelFor(candidates[i].classes, c);
            if (l >= 0 && (at < 0 || l < at)) at = l;
        }
        if (at < 0 || (level > 0 && at > level)) continue;  // not yours, or not yet
        const int rank = used.count(candidates[i].name) ? 2 : owned.count(candidates[i].name) ? 1 : 0;
        if (rank > bestRank || (rank == bestRank && at > bestLevel)) {
            best = static_cast<int>(i);
            bestLevel = at;
            bestRank = rank;
        }
    }
    return best;
}

std::optional<double> durationFactor(const std::vector<double>& ratios) {
    std::vector<double> ok;
    for (double r : ratios)
        if (r >= 1.02 && r <= 3.0) ok.push_back(r);  // shorter: clicked off; far longer: refreshed unseen
    if (ok.size() < 2) return std::nullopt;
    std::sort(ok.begin(), ok.end());
    const size_t n = ok.size();
    return n % 2 ? ok[n / 2] : (ok[n / 2 - 1] + ok[n / 2]) / 2;
}

std::optional<int> likelyTicks(const std::map<int, int>& runs) {
    std::optional<int> best;  // the most frequent, at least twice; a tie goes to the shorter
    int seen = 1;
    for (const auto& [ticks, n] : runs)
        if (ticks > 0 && n > seen) best = ticks, seen = n;
    return best;
}

std::optional<int> dotTicks(const std::map<int, int>& runs, int bookTicks) {
    std::optional<int> longest;
    for (const auto& [ticks, n] : runs)  // ascending: the last that qualifies is the longest
        if (ticks > 0 && n >= 2 && (bookTicks <= 0 || ticks <= 3 * bookTicks)) longest = ticks;
    if (!longest) return std::nullopt;
    int len = *longest;
    if (auto below = runs.find(len - 1); below != runs.end() && below->second >= 2) len -= 1;  // the pair: the lower
    return std::max(len, bookTicks);
}

std::vector<std::pair<int, std::string>> parseSpellbook(std::string_view text) {
    std::vector<std::pair<int, std::string>> out;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        sv line = text.substr(0, nl);
        text = nl == sv::npos ? sv{} : text.substr(nl + 1);
        int level = -1;
        sv name;
        while (!line.empty()) {
            const size_t tab = line.find('\t');
            const sv field = trim(line.substr(0, tab));
            line = tab == sv::npos ? sv{} : line.substr(tab + 1);
            int64_t v = 0;
            if (level < 0 && !field.empty() && toInt(field, v)) level = static_cast<int>(v);
            else if (field.size() > name.size() && !toInt(field, v)) name = field;  // the name: the longest text
        }
        if (level >= 0 && !name.empty()) out.emplace_back(level, std::string(name));
    }
    return out;
}

}  // namespace eqb

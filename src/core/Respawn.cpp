#include "core/Respawn.h"

#include <cmath>

#include <algorithm>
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

std::optional<int64_t> parseDuration(std::string_view text, int level) {
    std::string s(text);
    for (char& c : s) c = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    if (const size_t to = s.rfind(" to "); level > 0 && to != std::string::npos) {
        // The number after an '@' ("@l51", "@ l51", "@level 51").
        const auto levelIn = [](std::string_view part) {
            size_t i = part.find('@');
            while (i < part.size() && !digit(part[i])) ++i;
            int n = 0;
            for (; i < part.size() && digit(part[i]) && n < 1000; ++i) n = n * 10 + (part[i] - '0');
            return n;
        };
        const std::string_view all(s), first = all.substr(0, to), last = all.substr(to + 4);
        const int from = levelIn(first), until = levelIn(last);
        const auto low = parseDuration(first.substr(0, first.find('@'))), high = parseDuration(last.substr(0, last.find('@')));
        if (from > 0 && until > from && low && high) {
            const double share = static_cast<double>(std::clamp(level, from, until) - from) / (until - from);
            return std::llround((static_cast<double>(*low) + static_cast<double>(*high - *low) * share) / 6) * 6;  // in whole ticks
        }
    }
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

namespace eqb {

std::string placeholderKey(std::string_view name) {
    std::string out;
    bool space = false;
    for (char c : name) {
        if (c == ' ' || c == '\t' || c == '_') {
            space = !out.empty();
            continue;
        }
        if (space) out += ' ';
        space = false;
        out += (c >= 'A' && c <= 'Z') ? char(c - 'A' + 'a') : c == '`' ? '\'' : c;
    }
    for (std::string_view art : {"a ", "an ", "the "})
        if (out.rfind(art, 0) == 0) {
            out.erase(0, art.size());
            break;
        }
    return out;
}

namespace {

std::string lowered(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return out;
}

// A mob name a phrase starts with: up to a stop word or punctuation; empty if it doesn't look like one.
std::string nameAt(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '"' || s.front() == '\'' || s.front() == '*' || s.front() == ':'))
        s.remove_prefix(1);
    size_t end = 0;
    while (end < s.size() && s[end] != '.' && s[end] != ',' && s[end] != ';' && s[end] != '(' && s[end] != ')' &&
           s[end] != '"' && s[end] != '*' && s[end] != '\n' && s[end] != '!' && s[end] != ':')
        ++end;
    std::string name(s.substr(0, end));
    const std::string low = lowered(name);
    // Cut at the words that start the rest of the sentence.
    size_t cut = name.size();
    for (std::string_view stop : {" and ", " which ", " that ", " who ", " on ", " in ", " at ", " with ", " - ", " spawns",
                                  " is ", " has ", " will ", " for ", " near ", " to ", " (", " or "})
        if (const size_t at = low.find(stop); at != std::string::npos && at < cut) cut = at;
    name.resize(cut);
    while (!name.empty() && (name.back() == ' ' || name.back() == '\'')) name.pop_back();
    const std::string key = placeholderKey(name);
    if (key.empty() || key.size() > 40) return {};
    int words = 1;
    for (char c : key) {
        if (c == ' ') ++words;
        if (!((c >= 'a' && c <= 'z') || c == ' ' || c == '\'' || c == '-')) return {};  // digits: a location
    }
    if (words > 5) return {};
    // Words a mob's name doesn't start with: the sentence carried on past the list.
    const std::string first = key.substr(0, key.find(' '));
    if (first.size() < 2) return {};
    for (std::string_view no : {"he", "she", "they", "this", "these", "those", "that", "it", "note", "seems", "probably",
                                "found", "from", "similar", "maybe", "very", "killed", "killing", "normally", "unless",
                                "keep", "then", "entire", "passes", "be", "will", "known", "related", "and", "or", "also",
                                "usually", "sometimes", "often", "either", "both", "one", "two", "three", "several",
                                "other", "others", "any", "some", "each", "center", "roamer", "slave"})
        if (first == no) return {};
    for (std::string_view no : {"located", "spawn", "timer", "respawn", "rare", "same", "his ", "her ", "its ", "no ",
                                "not ", "always", "unknown", "random", "multiple", "none", "named", "placeholder"})
        if (key.rfind(no, 0) == 0 || key == no) return {};
    return key;
}

void addUnique(std::vector<std::string>& v, std::string k) {
    if (!k.empty() && std::find(v.begin(), v.end(), k) == v.end()) v.push_back(std::move(k));
}

}  // namespace

std::vector<std::string> placeholdersIn(std::string_view respawn, std::string_view notes) {
    std::vector<std::string> out;
    const std::string r = lowered(respawn);
    // "9 mins; orc pawn as PH."
    if (const size_t at = r.find(" as ph"); at != std::string::npos) {
        size_t from = r.find_last_of(";,(", at);
        from = from == std::string::npos ? 0 : from + 1;
        addUnique(out, nameAt(std::string_view(respawn).substr(from, at - from)));
    }
    // "60 min (Placeholder: a mist wolf)"
    if (const size_t at = r.find("placeholder:"); at != std::string::npos)
        addUnique(out, nameAt(std::string_view(respawn).substr(at + 12)));

    const std::string n = lowered(notes);
    const std::string_view orig = notes;
    for (size_t at = n.find("placeholder"); at != std::string::npos; at = n.find("placeholder", at + 11)) {
        const std::string_view before = std::string_view(n).substr(at >= 40 ? at - 40 : 0, at >= 40 ? 40 : at);
        if (before.size() >= 3 && before.substr(before.size() - 3) == "no ") continue;  // "has no placeholder"
        size_t after = at + 11;
        const bool plural = after < n.size() && n[after] == 's';
        if (plural) ++after;
        std::string_view rest = std::string_view(n).substr(after);
        std::string_view restOrig = orig.substr(after);
        auto take = [&](std::string_view prefix) {
            if (rest.rfind(prefix, 0) != 0) return false;
            rest.remove_prefix(prefix.size());
            restOrig.remove_prefix(prefix.size());
            return true;
        };
        if (take(" is always ") || take(" is ") || take(":") || take(" are") || take(" include")) {
            if (!plural) {
                const size_t e = restOrig.find_first_of(".\n");
                addUnique(out, nameAt(restOrig.substr(0, e == std::string_view::npos ? restOrig.size() : e)));
                continue;
            }
            // A list: bullets, one per line, as far as the bullets go; or inline to the sentence's end,
            // "a Straithbone Spider (necro), a briarweb spider (warrior), and raveners."
            std::string_view body = restOrig;
            while (!body.empty() && (body.front() == ' ' || body.front() == ':')) body.remove_prefix(1);
            std::vector<std::string> items;
            if (!body.empty() && (body.front() == '\n' || body.front() == '*')) {
                bool started = false;
                while (!body.empty() && items.size() < 16) {
                    const size_t e = body.find('\n');
                    std::string_view line = body.substr(0, e);
                    body.remove_prefix(e == std::string_view::npos ? body.size() : e + 1);
                    while (!line.empty() && (line.front() == ' ' || line.front() == '\r')) line.remove_prefix(1);
                    if (line.empty() && !started) continue;
                    if (line.empty() || line.front() != '*') break;
                    started = true;
                    items.emplace_back(line.substr(1));
                }
            } else {
                const size_t e = body.find_first_of(".\n");
                std::string list(body.substr(0, std::min<size_t>(e == std::string_view::npos ? body.size() : e, 200)));
                std::string flat;
                for (size_t i = 0; i < list.size(); ++i) {
                    if (lowered(std::string_view(list).substr(i, 5)) == " and ") {
                        flat += ',';
                        i += 4;
                    } else {
                        flat += list[i];
                    }
                }
                for (size_t p = 0; p <= flat.size();) {
                    size_t q = flat.find(',', p);
                    if (q == std::string::npos) q = flat.size();
                    items.push_back(flat.substr(p, q - p));
                    p = q + 1;
                }
            }
            for (const std::string& item : items) addUnique(out, nameAt(item));
            continue;
        }
        // "...with "a large rat" as a placeholder", "A Goblin Patriarch is the common placeholder"
        const std::string_view lead = orig.substr(0, at);
        static constexpr std::string_view kAs[] = {" as a ", " as the ", " as "};
        for (std::string_view as : kAs)
            if (lead.size() > as.size() && lowered(lead.substr(lead.size() - as.size())) == as) {
                std::string_view q = lead.substr(0, lead.size() - as.size());
                while (!q.empty() && (q.back() == '"' || q.back() == '\'' || q.back() == ' ')) q.remove_suffix(1);
                const size_t open = q.find_last_of("\"'");
                if (open != std::string_view::npos) addUnique(out, nameAt(q.substr(open + 1)));
                break;
            }
        for (std::string_view is : {" is the common ", " is the usual ", " is the ", " is a "})
            if (lead.size() > is.size() && lowered(lead.substr(lead.size() - is.size())) == is) {
                std::string_view q = lead.substr(0, lead.size() - is.size());
                const size_t start = q.find_last_of(".!\n*");
                addUnique(out, nameAt(start == std::string_view::npos ? q : q.substr(start + 1)));
                break;
            }
    }
    return out;
}

std::optional<LearnedRespawn> learnedRespawn(std::vector<int64_t> kills, const std::vector<int64_t>& zoneChanges) {
    std::sort(kills.begin(), kills.end());
    std::vector<int64_t> gaps;
    for (size_t i = 1; i < kills.size(); ++i) {
        const int64_t a = kills[i - 1], b = kills[i];
        const auto z = std::upper_bound(zoneChanges.begin(), zoneChanges.end(), a);
        if (z != zoneChanges.end() && *z < b) continue;  // you left in between: a fresh spawn, not a respawn
        const int64_t gap = b - a;
        if (gap < 60) return std::nullopt;  // two at once: there's more than one of it
        if (gap <= 2 * 86400) gaps.push_back(gap);
    }
    if (gaps.size() < 2) return std::nullopt;
    std::sort(gaps.begin(), gaps.end());
    if (gaps[1] * 4 > gaps[0] * 5) return std::nullopt;  // the shortest not seen again
    LearnedRespawn l{gaps[0], 0};
    for (int64_t g : gaps)
        if (g * 4 <= gaps[0] * 5) ++l.seen;
    return l;
}

}  // namespace eqb

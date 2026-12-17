#include "core/Quests.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <deque>

#include "core/Text.h"

namespace eqb {

QuestHeader parseQuestHeader(std::string_view text) {
    QuestHeader h;
    struct Field {
        sv key;
        std::string QuestHeader::*into;
    };
    static const Field kFields[] = {{"Start Zone:", &QuestHeader::startZone},     {"Quest Giver:", &QuestHeader::giver},
                                    {"Minimum Level:", &QuestHeader::minLevel},   {"Classes:", &QuestHeader::classes},
                                    {"Related Zones:", &QuestHeader::relatedZones}, {"Related NPCs:", &QuestHeader::relatedNpcs}};
    for (size_t a = 0; a < text.size();) {
        size_t e = text.find('\n', a);
        if (e == sv::npos) e = text.size();
        const sv l = trim(text.substr(a, e - a));
        a = e + 1;
        for (const Field& f : kFields)
            if (startsWith(l, f.key) && (h.*(f.into)).empty()) h.*(f.into) = std::string(trim(l.substr(f.key.size())));
    }
    for (size_t i = 0; i < h.minLevel.size(); ++i)
        if (h.minLevel[i] >= '0' && h.minLevel[i] <= '9') {
            h.level = std::atoi(h.minLevel.c_str() + i);
            break;
        }
    return h;
}

bool questForClasses(std::string_view line, const std::vector<std::string>& names) {
    const sv l = trim(line);
    if (l.empty() || names.empty()) return true;
    // "All", "Any", "Various" as words (not inside "Ball" or "Rangers").
    for (size_t a = 0; a < l.size();) {
        while (a < l.size() && !isalpha(static_cast<unsigned char>(l[a]))) ++a;
        size_t e = a;
        while (e < l.size() && isalpha(static_cast<unsigned char>(l[e]))) ++e;
        const sv w = l.substr(a, e - a);
        if (ieq(w, "all") || ieq(w, "any") || ieq(w, "various")) return true;
        a = e;
    }
    for (const std::string& n : names)
        if (icontains(l, n)) return true;
    return false;
}

bool questReward(std::string_view item, std::string_view pageText, const std::vector<std::string>& listedRewards) {
    for (const std::string& r : listedRewards)
        if (ieq(r, item)) return true;
    for (size_t a = 0; a < pageText.size();) {
        size_t e = pageText.find('\n', a);
        if (e == sv::npos) e = pageText.size();
        sv l = trim(pageText.substr(a, e - a));
        a = e + 1;
        if (!l.empty() && l.back() == ':') l.remove_suffix(1);
        if (ieq(trim(l), item)) return true;
    }
    return false;
}

namespace {
// "Capt Linarius says 'Hail" / "Camlend Serbold says, 'I say": the speaker, and what follows the quote.
bool npcSays(sv l, std::string& who, std::string& said) {
    const size_t at = findStr(l, " says");
    if (at == sv::npos || at == 0 || at > 48) return false;
    sv rest = l.substr(at + 5);
    eatPrefix(rest, ",");
    rest = trim(rest);
    if (!eatPrefix(rest, "'") && !eatPrefix(rest, "\"")) return false;
    const sv name = l.substr(0, at);
    if (!(name[0] >= 'A' && name[0] <= 'Z') || contains(name, ". ") || contains(name, ",")) return false;
    eatSuffix(rest, "'");
    who = std::string(name);
    said = std::string(trim(rest));
    return true;
}

// Mostly capitals, as the wiki's warnings are written ("MAKE 100% CERTAIN", "DO NOT HAND IN").
bool shouted(sv l) {
    if (contains(l, "IMPORTANT") || contains(l, "DO NOT") || contains(l, "DONT ") || contains(l, "MAKE SURE") ||
        contains(l, "CERTAIN"))
        return true;
    int upper = 0, letters = 0;
    for (char c : l)
        if (std::isalpha(static_cast<unsigned char>(c))) {
            ++letters;
            if (c >= 'A' && c <= 'Z') ++upper;
        }
    return letters >= 12 && upper * 10 >= letters * 7;
}
// "2. harmony" / "10) Kill": how much of the line is the number, 0 if it isn't numbered.
size_t numbered(sv l) {
    size_t i = 0;
    while (i < l.size() && i < 2 && isDigit(l[i])) ++i;
    if (i == 0 || i + 1 >= l.size() || (l[i] != '.' && l[i] != ')') || l[i + 1] != ' ') return 0;
    return i + 2;
}
}  // namespace

std::vector<QuestLine> questLines(std::string_view text) {
    using K = QuestLine::Kind;
    static const sv kShown[] = {"Start Zone:", "Quest Giver:", "Minimum Level:", "Recommended Level:", "Classes:"};
    std::vector<QuestLine> out;
    bool header = true;  // before the first heading or step: "Key: value" lines are facts
    for (size_t a = 0; a <= text.size();) {
        size_t e = text.find('\n', a);
        if (e == sv::npos) e = text.size();
        sv l = trim(text.substr(a, e - a));
        a = e + 1;
        if (l.empty() || (startsWith(l, "__") && endsWith(l, "__"))) continue;
        if (header && std::any_of(std::begin(kShown), std::end(kShown), [&](sv k) { return startsWith(l, k); })) continue;
        QuestLine q;
        std::string who, said;
        sv body = l;
        if (eatPrefix(body, "- ") || eatPrefix(body, "* ")) {
            q.kind = K::Step;
            body = trim(body);
            if (istartsWith(body, "(optional)")) {
                q.optional = true;
                body = trim(body.substr(10));
            }
            if (icontains(body, "[optional")) q.optional = true;
            q.text = std::string(body);
            header = false;
        } else if (size_t d = numbered(body)) {
            q.kind = K::Numbered;
            q.text = std::string(trim(body.substr(d)));
        } else if (istartsWith(body, "you say, '") || istartsWith(body, "you say '")) {
            q.kind = K::YouSay;
            body = body.substr(body.find('\'') + 1);
            eatSuffix(body, "'");
            q.text = std::string(trim(body));
        } else if (npcSays(body, who, said)) {
            q.kind = K::NpcSays;
            q.who = std::move(who);
            q.text = std::move(said);
        } else if (endsWith(body, ":") && body.size() <= 60 && !contains(body, ". ") && body[0] != '(') {
            q.kind = K::Heading;
            q.text = std::string(trim(body.substr(0, body.size() - 1)));
            header = header && (ieq(q.text, "Rewards") || ieq(q.text, "Reward"));
        } else if (istartsWith(body, "note") || istartsWith(body, "(important") || istartsWith(body, "important") ||
                   istartsWith(body, "warning")) {
            q.kind = K::Note;
            q.important = shouted(body);
            sv b = body;
            // "(IMPORTANT NOTE: With Ornate...)", "IMPORTANT: ...": the box says Important already.
            for (sv p : {sv("(important note"), sv("(important"), sv("important note"), sv("important"), sv("warning")})
                if (istartsWith(b, p)) {
                    const bool paren = b[0] == '(';
                    b = trim(b.substr(p.size()));
                    while (!b.empty() && (b[0] == ':' || b[0] == '-' || b[0] == '!')) b = trim(b.substr(1));
                    if (paren && endsWith(b, ")")) b = trim(b.substr(0, b.size() - 1));
                    if (paren && endsWith(b, ").")) b = b.substr(0, b.size() - 2);  // "...lest your turn ins be eaten)."

                    q.important = true;
                    break;
                }
            if (istartsWith(b, "note")) {
                b = b.substr(4);
                const sv rest = trim(b);
                if (!rest.empty() && (rest[0] == ':' || rest[0] == '-' || std::isupper(static_cast<unsigned char>(rest[0])))) {
                    b = rest;
                    while (!b.empty() && (b[0] == ':' || b[0] == '-')) b = trim(b.substr(1));
                } else {
                    b = body;  // "Notes on faction: ..." and the like read as they are
                }
            }
            q.text = std::string(b);
        } else if (sv k, v; header && splitFirst(body, ": ", k, v) && k.size() <= 24 && !trim(v).empty() &&
                                     std::isupper(static_cast<unsigned char>(k[0]))) {
            q.kind = K::Fact;
            q.who = std::string(trim(k));
            q.text = std::string(trim(v));
        } else if (!out.empty() && out.back().kind == K::Note && out.back().important && shouted(body)) {
            out.back().text += ' ';  // "IF YOU ARE NOT WARMLY FACTION YOU WILL LOSE YOUR ITEMS": the warning goes on
            out.back().text += body;
            continue;
        } else {
            q.kind = K::Text;
            q.text = std::string(body);
        }
        if (q.kind == K::Note && !q.text.empty() && q.text[0] >= 'a' && q.text[0] <= 'z') q.text[0] = char(q.text[0] - 'a' + 'A');
        out.push_back(std::move(q));
    }
    return out;
}

void ZoneGraph::add(int64_t from, int64_t to, const std::string& kind, const std::string& note) {
    if (from == to) return;
    auto put = [&](int64_t a, int64_t b) {
        auto& v = out_[a];
        if (std::none_of(v.begin(), v.end(), [&](const Hop& h) { return h.to == b && h.kind == kind; }))
            v.push_back({a, b, kind, note});
    };
    put(from, to);
    if (kind == "walk") put(to, from);
}

std::map<int64_t, int> ZoneGraph::hops(int64_t from) const {
    std::map<int64_t, int> dist{{from, 0}};
    std::deque<int64_t> q{from};
    while (!q.empty()) {
        const int64_t z = q.front();
        q.pop_front();
        auto it = out_.find(z);
        if (it == out_.end()) continue;
        for (const Hop& h : it->second)
            if (dist.emplace(h.to, dist[z] + 1).second) q.push_back(h.to);
    }
    return dist;
}

std::vector<ZoneGraph::Hop> ZoneGraph::route(int64_t from, int64_t to) const {
    if (from == to) return {};
    std::map<int64_t, Hop> via;  // zone -> the hop that reached it first
    std::deque<int64_t> q{from};
    via[from] = {};
    while (!q.empty() && !via.count(to)) {
        const int64_t z = q.front();
        q.pop_front();
        auto it = out_.find(z);
        if (it == out_.end()) continue;
        // Walking first, at equal hops: a translocator is a detour to a particular NPC.
        std::vector<Hop> next = it->second;
        std::stable_sort(next.begin(), next.end(), [](const Hop& a, const Hop& b) { return a.kind == "walk" && b.kind != "walk"; });
        for (const Hop& h : next)
            if (via.emplace(h.to, h).second) q.push_back(h.to);
    }
    if (!via.count(to)) return {};
    std::vector<Hop> path;
    for (int64_t z = to; z != from; z = via[z].from) path.push_back(via[z]);
    std::reverse(path.begin(), path.end());
    return path;
}

}  // namespace eqb

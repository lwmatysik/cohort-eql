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

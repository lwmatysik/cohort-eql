#include "core/Crawl.h"

#include <algorithm>
#include <map>
#include <set>
#include <unordered_map>

#include "core/Knowledge.h"

namespace eqb::crawl {

std::vector<Run> runs(const std::vector<std::pair<int64_t, std::string>>& zoneIns, const std::vector<Kill>& kills,
                      const std::vector<std::pair<int64_t, std::string>>& completions,
                      const std::vector<std::pair<int64_t, std::string>>& instances) {
    std::vector<Run> out;
    std::unordered_map<std::string, size_t> open;  // zone -> its run, until completed
    std::set<std::string> fresh;                   // dungeons (by key) with a newly created instance
    // The open run for a zone. Re-entering (`entering`) more than three hours after it began
    // starts a new one; kills never time out - you're still in there.
    auto live = [&](const std::string& zone, int64_t ts, bool entering) -> Run* {
        auto it = open.find(zone);
        if (it == open.end()) return nullptr;
        Run& r = out[it->second];
        if (r.completed || (entering && ts - r.start > kWindow)) {
            open.erase(it);
            return nullptr;
        }
        return &r;
    };
    auto begin = [&](const std::string& zone, int64_t ts) -> Run& {
        out.push_back(Run{zone, ts, ts, false, 0, {}});
        open[zone] = out.size() - 1;
        return out.back();
    };
    // Merge the streams by time; at equal times: instances, entries, completions, then kills
    // (the game prints the completion before the last "You have slain").
    size_t ii = 0, zi = 0, ki = 0, ci = 0;
    constexpr int64_t kNone = INT64_MAX;
    while (ii < instances.size() || zi < zoneIns.size() || ki < kills.size() || ci < completions.size()) {
        const int64_t ti = ii < instances.size() ? instances[ii].first : kNone;
        const int64_t tz = zi < zoneIns.size() ? zoneIns[zi].first : kNone;
        const int64_t tk = ki < kills.size() ? kills[ki].ts : kNone;
        const int64_t tc = ci < completions.size() ? completions[ci].first : kNone;
        if (ti <= tz && ti <= tk && ti <= tc) {
            fresh.insert(Knowledge::zoneKey(instances[ii++].second));
        } else if (tz <= tk && tz <= tc) {
            const auto& [ts, zone] = zoneIns[zi++];
            const std::string key = Knowledge::zoneKey(zone);
            if (fresh.erase(key)) {  // a new instance: whatever ran here before is over
                open.erase(zone);
                begin(zone, ts);
            } else if (!live(zone, ts, true)) {
                begin(zone, ts);
            }
        } else if (tc <= tk) {
            const auto& [ts, zone] = completions[ci++];
            Run* r = live(zone, ts, false);
            if (!r) r = &begin(zone, ts);
            r->completed = true;
            r->completedAt = ts;
            r->last = std::max(r->last, ts);
        } else {
            const Kill& k = kills[ki];
            Run* r = live(k.zone, k.ts, false);
            if (!r) {
                // The boss that finished it, logged just after the completion line.
                for (auto it = out.rbegin(); it != out.rend(); ++it)
                    if (it->zone == k.zone && it->completed && k.ts - it->completedAt <= 1) {
                        r = &*it;
                        break;
                    }
            }
            if (!r) r = &begin(k.zone, k.ts);  // the log started mid-zone
            r->kills.push_back(ki);
            r->last = std::max(r->last, k.ts);
            ++ki;
        }
    }
    return out;
}

std::vector<std::vector<std::pair<std::string, int64_t>>> motesByRun(const std::vector<Run>& all, const std::vector<MoteLoot>& loot) {
    std::vector<std::vector<std::pair<std::string, int64_t>>> out(all.size());
    for (const MoteLoot& l : loot) {
        // The latest run there that had begun: a new crawl of the same dungeon takes over from the
        // last one's chest.
        for (size_t i = all.size(); i-- > 0;) {
            const Run& r = all[i];
            if (r.zone != l.zone || r.start > l.ts) continue;
            if (r.completed && l.ts <= r.completedAt + kChestTime) {
                auto it = std::find_if(out[i].begin(), out[i].end(), [&](const auto& k) { return k.first == l.item; });
                if (it == out[i].end()) out[i].emplace_back(l.item, l.qty);
                else it->second += l.qty;
            }
            break;
        }
    }
    return out;
}

std::vector<MoteRow> moteRows(const std::vector<Run>& all, const std::vector<MoteLoot>& loot) {
    const auto by = motesByRun(all, loot);
    std::vector<MoteRow> out;
    for (size_t i = 0; i < all.size(); ++i) {
        const Run& r = all[i];
        if (!r.completed) continue;
        auto it = std::find_if(out.begin(), out.end(), [&](const MoteRow& m) { return m.zone == r.zone; });
        if (it == out.end()) {
            out.push_back({});
            it = out.end() - 1;
            it->zone = r.zone;
        }
        const int64_t took = std::max<int64_t>(0, r.completedAt - r.start);
        it->best = it->runs == 0 ? took : std::min(it->best, took);
        ++it->runs;
        it->seconds += took;
        it->last = std::max(it->last, r.completedAt);
        for (const auto& [item, n] : by[i]) {
            (item.rfind("Fragment", 0) == 0 ? it->fragments : it->motes) += n;
            auto k = std::find_if(it->kinds.begin(), it->kinds.end(), [&](const auto& x) { return x.first == item; });
            if (k == it->kinds.end()) it->kinds.emplace_back(item, n);
            else k->second += n;
        }
    }
    for (MoteRow& m : out)
        std::stable_sort(m.kinds.begin(), m.kinds.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    return out;
}

std::string nameKey(std::string_view name) {
    std::string s = Knowledge::normalize(name);
    std::replace(s.begin(), s.end(), '\'', '`');
    return s;
}

bool looksLikePet(std::string_view name) {
    const std::string s = nameKey(name);
    if (s.size() > 4 && s.compare(s.size() - 4, 4, " pet") == 0) return true;
    if (s.find(' ') != std::string::npos || s.size() < 4 || s.size() > 9) return false;
    // Generated pet names: one word, starting G J K L V X Z, ending in one of a few syllables.
    if (std::string_view("gjklvxz").find(s[0]) == std::string_view::npos) return false;
    for (const char* end : {"tik", "ekn", "obn", "ner", "arn", "ab", "er", "ar", "n"})
        if (s.size() > std::char_traits<char>::length(end) + 1 &&
            s.compare(s.size() - std::char_traits<char>::length(end), std::string::npos, end) == 0)
            return true;
    return false;
}

bool hasProperName(std::string_view name) {
    const std::string s = nameKey(name);
    return !(s.rfind("a ", 0) == 0 || s.rfind("an ", 0) == 0);
}

Checklist checklist(const std::string& zoneKey, const std::vector<WikiRare>& wiki, const std::vector<Run>& all,
                    const std::vector<Kill>& kills, const Run* current, const std::vector<Override>& overrides) {
    Checklist out;
    std::map<std::string, Item> items;  // by nameKey
    std::set<std::string> wikiKeys;
    for (const auto& w : wiki) {
        Item it;
        it.name = w.name;
        it.level = w.level;
        it.wiki = true;
        items[nameKey(w.name)] = it;
        wikiKeys.insert(nameKey(w.name));
    }
    // What your completed crawls of this dungeon killed: the rares are among them.
    for (const Run& r : all) {
        if (!r.completed || Knowledge::zoneKey(r.zone) != zoneKey) continue;
        ++out.completedRuns;
        std::set<std::string> seen;
        for (size_t i : r.kills) {
            const Kill& k = kills[i];
            const std::string key = nameKey(k.mob);
            if (looksLikePet(k.mob) || !seen.insert(key).second) continue;
            if (!wikiKeys.count(key) && !hasProperName(k.mob)) continue;  // commons aren't rares
            Item& it = items[key];
            if (it.name.empty()) it.name = k.mob;
            ++it.seenIn;
        }
    }
    // A crawl completes only once every rare is dead, so a wiki rare your completions never
    // touched wasn't one (or never spawns in Legends).
    for (auto& [key, it] : items)
        if (it.wiki && it.seenIn == 0 && out.completedRuns > 0) it.notNeeded = true;
    // You know better than both: your additions count, your removals don't.
    for (const Override& o : overrides) {
        Item& it = items[nameKey(o.name)];
        if (it.name.empty()) it.name = o.name;
        if (o.include) {
            it.mine = true;
            it.notNeeded = false;
        } else {
            it.removed = true;
            it.notNeeded = true;
        }
    }

    if (current) {
        std::map<std::string, Checklist::Other> others;
        for (size_t i : current->kills) {
            const Kill& k = kills[i];
            const std::string key = nameKey(k.mob);
            auto it = items.find(key);
            if (it != items.end() && !it->second.notNeeded) {
                if (!it->second.killed) {
                    it->second.killed = true;
                    it->second.killedAt = k.ts;
                    it->second.killer = k.killer;
                }
            } else if (!looksLikePet(k.mob)) {
                ++out.otherKills;
                if (it != items.end() && it->second.removed) continue;  // you've said it isn't a rare
                Checklist::Other& o = others[key];
                if (o.name.empty()) o.name = k.mob;
                ++o.count;
                o.last = std::max(o.last, k.ts);
            }
        }
        for (auto& [key, o] : others) out.others.push_back(std::move(o));
        std::sort(out.others.begin(), out.others.end(), [](const Checklist::Other& a, const Checklist::Other& b) {
            return a.count != b.count ? a.count < b.count : a.last > b.last;
        });
    }
    for (auto& [key, it] : items) {
        if (it.notNeeded) continue;
        ++out.rares;
        if (it.killed) ++out.raresKilled;
    }
    for (auto& [key, it] : items) out.items.push_back(std::move(it));
    // To do first (most-seen first), then done, then the ones you've never needed.
    std::stable_sort(out.items.begin(), out.items.end(), [](const Item& a, const Item& b) {
        auto rank = [](const Item& i) { return i.notNeeded ? 2 : i.killed ? 1 : 0; };
        if (rank(a) != rank(b)) return rank(a) < rank(b);
        if (a.seenIn != b.seenIn) return a.seenIn > b.seenIn;
        return a.name < b.name;
    });
    return out;
}

}  // namespace eqb::crawl

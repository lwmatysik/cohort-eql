#include "core/Raids.h"

#include <algorithm>
#include <set>

#include "core/Knowledge.h"

namespace eqb::raids {
namespace {

struct Def {
    const char* name;
    const char* era;
    std::vector<const char*> bosses;
};
const std::vector<Def>& defs() {
    static const std::vector<Def> d = {
        {"Master Yael", "Classic", {"Master Yael"}},
        {"Phinigel Autropos", "Classic", {"Phinigel Autropos"}},
        {"Lady Vox", "Classic", {"Lady Vox"}},
        {"Lord Nagafen", "Classic", {"Lord Nagafen"}},
        {"Innoruuk", "Classic", {"Innoruuk"}},
        {"Cazic Thule", "Classic", {"Cazic Thule"}},
        {"Drusella Sathir", "Kunark", {"Drusella Sathir"}},
        {"Faydedar", "Kunark", {"Faydedar"}},
        {"Skyfire dragons", "Kunark", {"Severilous", "Talendor", "Gorenaire"}},
        {"Trakanon", "Kunark", {"Trakanon"}},
        {"Chardok Royals", "Kunark", {"Prince Selrach", "Overking Bathezid", "Queen Velazul"}},
        // Legends' own: Venril Sathir has taken the Peak, and Silverwing, Xygoz and Druushk are gone.
        {"Veeshan's Peak", "Kunark", {"Commander Grimsnarl", "Drolvarg Scoundrel", "Venril`s Left Hand", "Venril Sathir", "Nexona", "Hoshkar", "Phara Dar"}},
    };
    return d;
}

std::string key(std::string_view s) {
    std::string k = Knowledge::normalize(s);
    std::replace(k.begin(), k.end(), '-', ' ');  // the log's Cazic-Thule
    std::replace(k.begin(), k.end(), '\'', '`');
    return k;
}

// "Innoruuk, the Prince of Hate" is Innoruuk; "Innoruuk`s Chosen" and "Severilous pet" aren't.
bool isBoss(const std::string& mob, const std::string& boss) {
    if (mob.compare(0, boss.size(), boss) != 0) return false;
    if (mob.size() == boss.size()) return true;
    if (mob[boss.size()] != ' ' && mob[boss.size()] != ',') return false;
    return !(mob.size() > 4 && mob.compare(mob.size() - 4, 4, " pet") == 0);
}

}  // namespace

int raidTier(std::string_view zone) {
    size_t at = std::string_view::npos;
    for (const std::string_view kind : {" - Solo", " - Group", " - Raid"})
        if (const size_t p = zone.rfind(kind); p != std::string_view::npos) at = p + kind.size();
    if (at == std::string_view::npos) return -1;
    if (at == zone.size()) return 0;
    if (zone[at] != ' ' || at + 1 >= zone.size()) return -1;
    const char c = zone[at + 1];
    return c >= '0' && c < '0' + kTiers ? c - '0' : -1;
}

Week week(const std::vector<Kill>& kills, const std::vector<TaskEvent>& tasks, int64_t weekStart) {
    Week out;
    std::vector<std::vector<std::string>> bossKeys;
    for (const Def& d : defs()) {
        Row r;
        r.name = d.name;
        r.era = d.era;
        r.bossCount = static_cast<int>(d.bosses.size());
        std::vector<std::string> keys;
        for (const char* b : d.bosses) {
            if (!r.bosses.empty()) r.bosses += ", ";
            r.bosses += b;
            keys.push_back(key(b));
        }
        bossKeys.push_back(std::move(keys));
        out.rows.push_back(std::move(r));
    }
    std::vector<std::array<std::set<size_t>, kTiers>> down(out.rows.size());  // this week's bosses
    for (const Kill& k : kills) {
        const int tier = raidTier(k.zone);
        if (tier < 0) continue;
        const std::string mob = key(k.mob);
        for (size_t i = 0; i < out.rows.size(); ++i)
            for (size_t b = 0; b < bossKeys[i].size(); ++b) {
                if (!isBoss(mob, bossKeys[i][b])) continue;
                Row& r = out.rows[i];
                ++r.killsEver;
                r.lastEver = std::max(r.lastEver, k.ts);
                if (k.ts < weekStart) continue;
                Cell& c = r.tiers[static_cast<size_t>(tier)];
                c.last = std::max(c.last, k.ts);
                down[i][static_cast<size_t>(tier)].insert(b);
            }
    }
    for (size_t i = 0; i < out.rows.size(); ++i)
        for (size_t t = 0; t < kTiers; ++t) {
            Cell& c = out.rows[i].tiers[t];
            c.killed = static_cast<int>(down[i][t].size());
            if (c.killed == 0 || c.killed == out.rows[i].bossCount) continue;
            for (size_t b = 0; b < bossKeys[i].size(); ++b)
                if (!down[i][t].count(b)) c.missing += (c.missing.empty() ? "" : ", ") + std::string(defs()[i].bosses[b]);
        }

    // "Potential of the Void - Innoruuk - Weekly", "Fragment of the Void - Chardok Royals - Weekly"
    for (const TaskEvent& e : tasks) {
        const std::string t = key(e.task);
        const bool potential = t.rfind("potential of the void", 0) == 0;
        if (!potential && t.rfind("fragment of the void", 0) != 0) continue;
        for (size_t i = 0; i < out.rows.size(); ++i) {
            Row& r = out.rows[i];
            bool about = t.find(key(r.name)) != std::string::npos;
            for (const std::string& b : bossKeys[i]) about = about || t.find(b) != std::string::npos;
            if (!about) continue;
            if (e.event == "assigned") {
                r.taskHeld = true;
                r.taskTaken = e.ts;
            } else if (e.event == "updated") {
                // One boss: the update is the kill. Several: done once they're all down.
                bool all = r.bossCount == 1;
                for (const Cell& c : r.tiers) all = all || c.killed == r.bossCount;
                if (r.bossCount == 1) r.taskHeld = false;
                if (e.ts < weekStart || !all) continue;
                r.taskHeld = false;
                if (!r.taskDone) ++(potential ? out.potentials : out.fragments);
                r.taskDone = true;
            }
        }
    }
    return out;
}

}  // namespace eqb::raids

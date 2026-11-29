#pragma once
// Turning an encounter's per-actor maps into sorted display rows. Shared by the Combat tab, the
// floating overlay and the Overview's damage card.

#include <QString>

#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/Tracker.h"

namespace eqb::ui {

enum class MeterMode { Dealt = 0, Taken = 1, Heals = 2 };

struct ActorView {
    std::string key;
    QString label;
    bool you = false;   // you, or (unmerged) your pet
    int64_t total = 0, max = 0;
    int hits = 0, crits = 0, misses = 0, meleeHits = 0, resists = 0;
    int64_t first = 0, last = 0;
    std::map<std::string, SkillStat> skills;
    std::vector<int32_t> tl;  // per-second lane, pets folded in when merged

    // Melee swings that landed (Dealt) or that you avoided (Taken); < 0 when there were none.
    double hitRate() const { return meleeHits + misses > 0 ? 100.0 * meleeHits / (meleeHits + misses) : -1; }
    double avoidRate() const { return hits + misses > 0 ? 100.0 * misses / (hits + misses) : -1; }
    double critRate() const { return hits > 0 ? 100.0 * crits / hits : 0; }
};

// One side of an encounter as rows sorted by total, optionally folding pets into their owner.
std::vector<ActorView> buildActors(const Encounter& e, MeterMode mode, bool mergePets,
                                   const std::unordered_map<std::string, std::string>& pets,
                                   const std::string& character);

}  // namespace eqb::ui

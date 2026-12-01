#pragma once
// What a mob drops: what it's dropped for you (from your log), one row an item whatever upgrade
// tier it came at, most often first - then what the wiki lists that it never has.
#include <cstdint>
#include <string>
#include <vector>

namespace eqb {

class Knowledge;
class Store;

struct MobDrop {
    std::string item;  // without its tier ("Star Ruby Earring", not "... +1")
    int64_t drops = 0, qty = 0, sold = 0, last = 0;
    bool wikiOnly = false;
    std::vector<int> tiers;  // the upgrade tiers it came at
};

std::vector<MobDrop> mobDrops(Store& db, const Knowledge& k, int64_t logId, const std::string& mob);

}  // namespace eqb

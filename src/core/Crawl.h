#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace eqb::crawl {

// Dungeon Crawls, rebuilt from the log. A run starts at the zone-in after "Player X creating
// instance <dungeon>", or failing that when you enter the zone; it survives leaving and coming
// back within three hours (re-entering later starts a new one), never times out while you're
// still in there, and ends with "You have completed the Dungeon Crawl". Instance names keep runs
// apart ("Befallen 4 (Refined)" is not "Befallen 2 (Adaptive)").
constexpr int64_t kWindow = 3 * 3600;

struct Kill {
    int64_t ts = 0;
    std::string zone, mob, killer;
};

struct Run {
    std::string zone;          // as the log names the instance
    int64_t start = 0, last = 0;
    bool completed = false;
    int64_t completedAt = 0;
    std::vector<size_t> kills;  // indices into the kill list
};

// Events must each be in time order.
std::vector<Run> runs(const std::vector<std::pair<int64_t, std::string>>& zoneIns, const std::vector<Kill>& kills,
                      const std::vector<std::pair<int64_t, std::string>>& completions,
                      const std::vector<std::pair<int64_t, std::string>>& instances = {});

// The motes (and fragments) of potential a completed crawl gave you: looted in it, or from its
// Reward Chest just after.
struct MoteLoot {
    int64_t ts = 0;
    std::string zone, item;
    int64_t qty = 1;
};
constexpr int64_t kChestTime = 10 * 60;  // how long after finishing the chest's loot still counts
// One dungeon at one difficulty: your completed crawls of it.
struct MoteRow {
    std::string zone;  // "Nektropos Castle 4 (Refined)"
    int runs = 0;
    int64_t seconds = 0, best = 0, last = 0;  // time in all, the quickest, when you last finished
    int64_t motes = 0, fragments = 0;
    std::vector<std::pair<std::string, int64_t>> kinds;  // "Mote of Major Potential", how many; most first
};
// What each run in `all` gave (0 for ones not completed), by its index.
std::vector<std::vector<std::pair<std::string, int64_t>>> motesByRun(const std::vector<Run>& all, const std::vector<MoteLoot>& loot);
std::vector<MoteRow> moteRows(const std::vector<Run>& all, const std::vector<MoteLoot>& loot);

// "Rosch Val L`vlor" and "rosch val l'vlor" are the same mob.
std::string nameKey(std::string_view name);
// A player's pet: "the thaumaturgist pet", or a generated name like "Jebn", "Gabtik", "Xener".
bool looksLikePet(std::string_view name);
// Named, as opposed to "a froglok tactician"-style commons (which can still be rares).
bool hasProperName(std::string_view name);

struct Item {
    std::string name;      // display name
    std::string level;     // from the wiki, if known
    bool wiki = false;     // on the wiki's rare list for this zone
    int seenIn = 0;        // how many of your completed crawls here killed it
    bool notNeeded = false;  // wiki-listed, but you've completed crawls here without it
    bool mine = false;     // you added it
    bool removed = false;  // you took it off the list
    bool killed = false;   // in the current run
    int64_t killedAt = 0;
    std::string killer;
};
struct WikiRare {
    std::string name, level;
};
// Your own corrections for a dungeon: add a rare the data misses, or take one off.
struct Override {
    std::string name;
    bool include = true;
};

struct Checklist {
    std::vector<Item> items;  // still to kill first, then done
    int completedRuns = 0;    // your completed crawls of this dungeon (any difficulty)
    int rares = 0, raresKilled = 0, otherKills = 0;  // for the current run
    // The current run's kills that aren't on the list: name and how many, fewest first (a rare
    // dies once; commons come in packs), then most recent.
    struct Other { std::string name; int count; int64_t last; };
    std::vector<Other> others;
};

// The checklist for one dungeon: the wiki's rares plus every named mob your completed crawls of
// it killed, ticked off against `current` (may be null). `zoneKey` is Knowledge::zoneKey form;
// runs whose zone has another key are ignored.
Checklist checklist(const std::string& zoneKey, const std::vector<WikiRare>& wiki, const std::vector<Run>& all,
                    const std::vector<Kill>& kills, const Run* current, const std::vector<Override>& overrides = {});

}  // namespace eqb::crawl

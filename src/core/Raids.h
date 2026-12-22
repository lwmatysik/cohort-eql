#pragma once
// Raid lockouts, from your log. A raid instance is named "<zone> - Solo 4 (Refined)" (a crawl or a
// plain instance has no " - Solo"), so a boss killed in one says which raid and which difficulty.
// Each raid pays in full once a week per difficulty, and one extra piece again 18 hours after a
// kill (eqlwiki, "Raid Encounters"). The Voidling's weekly tasks pay a Void-Touched Potential or a
// Void Fragment, once a week per raid whatever the difficulty.
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace eqb::raids {

constexpr int kTiers = 5;  // plain, 1 (Awakened), 2 (Adaptive), 3 (Fused), 4 (Refined)
constexpr int64_t kAgain = 18 * 3600;
constexpr int kPotentialsAWeek = 3;

struct Kill {
    int64_t ts = 0;
    std::string zone, mob;
};
struct TaskEvent {
    int64_t ts = 0;
    std::string task, event;  // event: assigned | updated
};

struct Cell {
    int killed = 0;        // of the raid's bosses, this week
    int64_t last = 0;      // the latest boss kill this week
    std::string missing;   // the bosses still up, when only some are down
};
struct Row {
    std::string name;      // "Skyfire dragons"
    std::string era;       // "Classic" | "Kunark"
    std::string bosses;    // "Severilous, Talendor, Gorenaire"
    int bossCount = 1;
    std::array<Cell, kTiers> tiers;
    bool taskHeld = false;  // the Voidling's task taken, not done
    int64_t taskTaken = 0;  // ...when
    bool taskDone = false;  // ...done this week
    int64_t lastEver = 0;
    int killsEver = 0;      // kills of its bosses, any week
};
struct Week {
    std::vector<Row> rows;
    int potentials = 0;  // Void-Touched Potential tasks done this week (three at most)
    int fragments = 0;   // Void Fragment tasks done this week
};

// "Nagafen's Lair - Solo 4 (Refined)" -> 4; "Chardok - Solo" -> 0; not a raid instance -> -1.
int raidTier(std::string_view zone);
// Kills and tasks from any time, in time order; `weekStart` is the last weekly reset.
Week week(const std::vector<Kill>& kills, const std::vector<TaskEvent>& tasks, int64_t weekStart);

}  // namespace eqb::raids

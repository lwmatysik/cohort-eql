#pragma once
// How you level: per level, per run, per zone, per day, and right now - from the experience lines
// ("You gain experience! (1.325%)", a percent of the level you're on), the dings, your /who lines
// and when you were playing.
//
// Time is *active* time: the gaps between things happening in the log, each counted in full up to
// ten minutes and not at all past that - logged out, AFK and long breaks don't count, a quiet
// minute between pulls does.
// Levels get harder as they go (1-2 in a minute, 41-42 in an hour), so levels are only ever
// compared with the same level: your 41 this run against your 41 last run.
//
// A run is a stretch of dings a level at a time. The level going down or jumping up - a
// reincarnation, a class switch, play the log didn't see - starts the next one.
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace eqb {

// The level cap (Kunark's): experience there goes to AA only. Below it the log's percent is always of
// the level, though AA points come too; at it, once the level's bar is full, the log gives no percent.
constexpr int kLevelCap = 55;
constexpr int kOldLevelCap = 50;  // before Kunark: experience without a percent at 50 was at the cap
constexpr int kCapBand = 100;     // the band of experience at the cap (AA): after every band of levels

struct LevelInput {
    struct Exp {
        int64_t ts = 0;
        std::string zone;
        double pct = 0;   // of a level; 0 when the line didn't say
        bool party = false;
        bool bonus = false;  // "(with a bonus)": a server event's extra experience
    };
    struct Ding {
        int64_t ts = 0;
        int level = 0;  // the level reached
    };
    struct Who {
        int64_t ts = 0;
        int level = 0;
        std::string classes, race;  // "SHD/SHM/NEC", "Dark Elf"
    };
    struct AA {
        int64_t ts = 0;
        int gained = 0;
    };
    std::vector<Exp> exp;       // oldest first, as are the rest
    std::vector<Ding> dings;
    std::vector<Who> who;
    std::vector<AA> aa;
    std::vector<int64_t> activity;  // when anything at all happened (any order; sorted here)
    int64_t sessionStart = 0;       // your last login (0: the log has none, so its first event)
};

struct LevelStats {
    struct Level {
        int level = 0;
        int64_t start = 0, end = 0;  // reached it; reached the next (0 while you're on it)
        int64_t activeSecs = 0;
        int kills = 0;               // experience lines
        double pct = 0;              // experience the log gave a number for, in percent of the level
        double bonusShare = 0;       // of that, the part gained while a bonus event was on
        std::string zone;            // where most of it came from
        bool complete() const { return end > 0; }
    };
    struct Run {
        int64_t start = 0, end = 0;
        int fromLevel = 0, toLevel = 0;
        std::string classes, race;  // from your /who lines in it ("" if you never typed /who)
        std::vector<Level> levels;
        int64_t activeSecs = 0;
    };
    std::vector<Run> runs;  // oldest first

    // Where you level best: per ten-level band (0: 1-10, 1: 11-20 ... kCapBand: AA at the cap), each
    // zone you've spent twenty minutes or more in, by experience per active hour. In kCapBand the
    // percents are of an AA point: from the points gained there.
    struct Zone {
        int band = 0;
        std::string zone;
        double pctPerHour = 0, killsPerHour = 0, pctPerKill = 0;
        int64_t activeSecs = 0;
        int kills = 0;
        double groupedShare = 0;
    };
    std::vector<Zone> zones;  // by band, then best first

    struct Day {
        int64_t day = 0;  // local midnight
        int levels = 0;
        double pct = 0;
        int64_t activeSecs = 0;
    };
    std::vector<Day> days;  // oldest first

    // Per band: experience per active hour solo against grouped. (Not with a bonus against without:
    // bonus events come on whatever run you're on then, so that compares runs, not the bonus.)
    struct Band {
        int band = 0;
        double solo = 0, grouped = 0;  // percent of a level per active hour (0: none)
    };
    std::vector<Band> bands;

    // Right now.
    struct Now {
        int level = 0;
        double pctInto = -1;            // into the level (< 0: unknown)
        double rate20 = 0, rate60 = 0;  // percent of a level per active hour, the last 20 / 60 active minutes
        std::optional<int64_t> etaSecs;  // active time to the next level at rate60
        std::optional<int> killsToLevel; // at the last hour's experience per kill
        std::optional<int64_t> typicalSecs;  // your usual active time for this level, in earlier runs
        int64_t onLevelSecs = 0;        // active time on this level so far
        // AA points an hour since you logged in, waits and all: points are few and camps are mostly
        // waiting, so a rate over the active minutes alone reads many times too high. < 0: too soon.
        double aaPerHour = -1;
        bool capped = false;            // at the level cap: the experience is going to AA
        // At the cap, estimates: the log gives no percent there, so from the active time your last
        // few points took.
        std::optional<int64_t> aaTypicalSecs;  // active time a point takes
        double aaPctInto = -1;                 // into the next AA point (< 0: unknown)
        std::optional<int64_t> aaEtaSecs;      // active time to the next AA point
        bool bonus = false;             // the last experience came with a bonus
    };
    Now now;
};

LevelStats levelStats(LevelInput in, int64_t now);

// A zone as the stats pool it: instances of one kind together ("Befallen 4 (Refined)" and
// "Befallen 2 (Refined)" are "Befallen (Refined)"; the tier stays, it changes the experience).
std::string poolZone(const std::string& zone);
int levelBand(int level);  // 1-10 -> 0, 11-20 -> 1 ...
std::string bandName(int band);  // "1-10", "11-20" ...

}  // namespace eqb

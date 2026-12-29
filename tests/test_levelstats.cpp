// Leveling statistics: runs, active time, levels compared with the same level, zones, now.
#include "check.h"
#include <cmath>

#include "core/LevelStats.h"

using namespace eqb;

namespace {
constexpr int64_t M = 60;  // seconds in a minute
constexpr int64_t T0 = 1'790'000'000;

// `kills` experience lines from `from`, one every `every` seconds, `pct` each.
void grind(LevelInput& in, int64_t from, int kills, int64_t every, double pct, const char* zone, bool party = false,
           bool bonus = false) {
    for (int k = 1; k <= kills; ++k) in.exp.push_back({from + k * every, zone, pct, party, bonus});
}
}  // namespace

TEST(leveling_runs_active_time_and_now) {
    LevelInput in;
    // Run 1: ding 10; 20 minutes in the Crypt (bonus weekend), logged out three hours, 10 more
    // minutes there; ding 11; 30 minutes in the Ruins; ding 12.
    in.dings.push_back({T0, 10});
    grind(in, T0, 20, M, 3.0, "Crypt", false, true);                 // 60% over 20 min
    grind(in, T0 + 20 * M + 3 * 3600, 10, M, 4.0, "Crypt", false, true);  // 40% over 10 min
    in.dings.push_back({T0 + 30 * M + 3 * 3600 + 10, 11});
    const int64_t r1l11 = T0 + 30 * M + 3 * 3600 + 10;
    grind(in, r1l11, 30, M, 10.0 / 3, "Ruins");
    in.dings.push_back({r1l11 + 30 * M + 10, 12});
    // Run 2 (reincarnated): ding 10 again a day later; grouped in the Ruins, 25 minutes; ding 11;
    // 10 minutes in, 25% of the way.
    const int64_t r2 = T0 + 86400;
    in.who.push_back({r2 - 60, 9, "SHD/SHM/NEC", "Dark Elf"});
    in.dings.push_back({r2, 10});
    grind(in, r2, 25, M, 100.0 / 25, "Ruins", true);
    in.dings.push_back({r2 + 25 * M + 5, 11});
    grind(in, r2 + 25 * M + 5, 10, M, 2.5, "Ruins");
    const int64_t now = r2 + 35 * M + 10;

    const LevelStats s = levelStats(in, now);
    CHECK_EQ(s.runs.size(), size_t(2));
    if (s.runs.size() == 2) {
        const auto& a = s.runs[0];
        CHECK_EQ(a.fromLevel, 10);
        CHECK_EQ(a.toLevel, 12);
        CHECK_EQ(a.levels.size(), size_t(3));
        if (a.levels.size() == 3) {
            // Level 10 took 30 minutes of play, not 3.5 hours: the logout doesn't count.
            CHECK(a.levels[0].activeSecs >= 29 * M && a.levels[0].activeSecs <= 31 * M);
            CHECK(a.levels[0].complete());
            CHECK(std::abs(a.levels[0].pct - 100) < 0.01);
            CHECK(std::abs(a.levels[0].bonusShare - 1.0) < 0.01);  // all on the bonus weekend
            CHECK_EQ(a.levels[0].zone, "Crypt");
            CHECK_EQ(a.levels[1].zone, "Ruins");
        }
        const auto& b = s.runs[1];
        CHECK_EQ(b.classes, "SHD/SHM/NEC");  // from the /who just before it began
        CHECK_EQ(b.race, "Dark Elf");
        CHECK_EQ(b.fromLevel, 10);
        CHECK(!b.levels.empty() && b.levels[0].activeSecs < 27 * M);  // faster this time
    }
    // Now: level 11, 25% in after 10 minutes - 150% an hour; 75% to go: 30 minutes, 30 kills.
    CHECK_EQ(s.now.level, 11);
    CHECK(std::abs(s.now.pctInto - 25) < 0.01);
    CHECK(s.now.rate20 > 100);
    CHECK(s.now.etaSecs && *s.now.etaSecs > 25 * M && *s.now.etaSecs < 60 * M);
    CHECK(s.now.killsToLevel && *s.now.killsToLevel > 20);
    CHECK(s.now.typicalSecs && *s.now.typicalSecs >= 30 * M && *s.now.typicalSecs <= 31 * M);  // run 1's level 11
    // Zones for levels 1-10 (band 0... these are 10, so band 0): the grouped Ruins beat the Crypt.
    std::vector<LevelStats::Zone> band0;
    for (const auto& z : s.zones)
        if (z.band == 0) band0.push_back(z);
    CHECK(band0.size() >= 2);
    if (band0.size() >= 2) {
        CHECK_EQ(band0[0].zone, "Ruins");
        CHECK(band0[0].pctPerHour > band0[1].pctPerHour);
        CHECK(band0[0].groupedShare > 0.9);
    }
    // Solo against grouped, per band.
    bool sawBand0 = false;
    for (const auto& b : s.bands)
        if (b.band == 0) {
            sawBand0 = true;
            CHECK(b.grouped > b.solo);
        }
    CHECK(sawBand0);
    // Days: two of them, each with levels gained.
    CHECK(s.days.size() >= 2);
}

TEST(leveling_bands) {
    CHECK_EQ(levelBand(1), 0);
    CHECK_EQ(levelBand(10), 0);
    CHECK_EQ(levelBand(11), 1);
    CHECK_EQ(levelBand(50), 4);
    CHECK_EQ(bandName(4), "41-50");
    CHECK_EQ(levelBand(51), 5);
    CHECK(levelBand(54) != kCapBand);
    CHECK_EQ(bandName(5), "51-54");
}

TEST(leveling_zone_pools) {
    CHECK_EQ(poolZone("Befallen 4 (Refined)"), "Befallen (Refined)");
    CHECK_EQ(poolZone("The Plane of Hate 2 (Adaptive)"), "The Plane of Hate (Adaptive)");
    CHECK_EQ(poolZone("Nagafen's Lair - Solo 2 (Adaptive)"), "Nagafen's Lair - Solo (Adaptive)");
    CHECK_EQ(poolZone("The Castle of Mistmoore"), "The Castle of Mistmoore");
    CHECK_EQ(poolZone("Kedge Keep 2"), "Kedge Keep");
}

// Switching class: the level drops to the other class's with no ding, then jumps back up past where
// the main class was. The other class is a run of its own; the main one carries on, the level it
// was left on unfinished (its time is split between the classes), the ones the log didn't see missing.
TEST(leveling_class_switch_and_unseen_levels) {
    LevelInput in;
    for (int l = 38; l <= 40; ++l) in.dings.push_back({T0 + (l - 38) * 3600, l});  // main class 38-40
    in.dings.push_back({T0 + 4 * 3600, 11});                                        // another class: 10 -> 11
    in.dings.push_back({T0 + 8 * 3600, 44});                                        // back on the main (43 by now)
    in.dings.push_back({T0 + 9 * 3600, 45});
    for (int k = 0; k < 9 * 60; ++k) in.exp.push_back({T0 + k * 60, "Zone", 0.5, false, false});
    const LevelStats s = levelStats(in, T0 + 9 * 3600 + 600);
    CHECK_EQ(s.runs.size(), size_t(2));
    if (s.runs.size() == 2) {
        const auto& other = s.runs[0];
        const auto& main = s.runs[1];  // the newest last: it has the latest ding
        CHECK_EQ(other.fromLevel, 11);
        CHECK(!other.levels.back().complete());
        CHECK_EQ(main.fromLevel, 38);
        CHECK_EQ(main.toLevel, 45);
        CHECK_EQ(main.levels.size(), size_t(5));  // 38 39 40 44 45: 41-43 unseen
        if (main.levels.size() == 5) {
            CHECK(main.levels[1].complete());   // 39
            CHECK(!main.levels[2].complete());  // 40: switched away
            CHECK(main.levels[3].complete());   // 44
            CHECK(main.levels[3].activeSecs >= 3500 && main.levels[3].activeSecs <= 3600);
        }
    }
    CHECK_EQ(s.now.level, 45);

    // Days away and a few levels higher, no drop: the same run, the levels between unseen.
    LevelInput gap;
    gap.dings = {{T0, 20}, {T0 + 3600, 21}, {T0 + 5 * 86400, 25}, {T0 + 5 * 86400 + 3600, 26}};
    const LevelStats g = levelStats(gap, T0 + 5 * 86400 + 4000);
    CHECK_EQ(g.runs.size(), size_t(1));
    if (!g.runs.empty()) CHECK(!g.runs[0].levels[1].complete());  // 21: then the log lost you
}

// AA an hour: over the whole session, waits and all. A boss every 17 minutes for three hours and one
// point is a third of a point an hour, however few minutes of it were fighting.
TEST(leveling_aa_pace_is_the_whole_session) {
    LevelInput in;
    in.dings = {{T0 - 86400, 50}};
    in.aa = {{T0 - 7200, 5}, {T0 + 10700, 1}};  // the first: before this login
    in.sessionStart = T0;
    for (int64_t t = T0 + 1000; t <= T0 + 10800; t += 1050) in.exp.push_back({t, "Camp", 0, false, false});
    const auto at = [&](int64_t t) { return levelStats(in, t).now.aaPerHour; };
    CHECK(std::abs(at(T0 + 10800) - 1.0 / 3) < 0.001);
    CHECK(std::abs(at(T0 + 21600) - 1.0 / 6) < 0.001);  // it falls while you wait
    CHECK_EQ(at(T0 + 3600), 0.0);
    CHECK(at(T0 + 200) < 0);  // too soon to say
}

// Kunark: 50 is a level like any other. The percent is of the level, though AA points come as well.
TEST(leveling_past_fifty) {
    LevelInput in;
    in.dings = {{T0, 49}, {T0 + 3600, 50}};
    grind(in, T0 + 3600, 40, M, 1.5, "Cabilis");
    in.aa = {{T0 + 3600 + 13 * M, 1}, {T0 + 3600 + 26 * M, 1}};
    const LevelStats s = levelStats(in, T0 + 3600 + 40 * M);
    CHECK_EQ(s.now.level, 50);
    CHECK(!s.now.capped);
    CHECK(std::abs(s.now.pctInto - 60) < 0.01);  // not reset by the points
    CHECK(s.now.etaSecs && std::abs(static_cast<double>(*s.now.etaSecs) - 1600) < 60);  // 40% at 1.5% a minute
    CHECK(s.now.killsToLevel && *s.now.killsToLevel == 27);
    for (const auto& z : s.zones) CHECK_EQ(z.band, 4);
}

// At the cap the log gives no percent: the next point is estimated from the last ones, and zones
// rank by the points gained in them. A stray percent (a death won back) isn't progress to a point.
TEST(leveling_at_the_cap) {
    LevelInput in;
    in.dings = {{T0, 54}, {T0 + 3600, 55}};
    const int64_t c = T0 + 3600;
    grind(in, c, 60, M, 0, "Sebilis");       // a point each 20 minutes
    grind(in, c + 60 * M, 40, M, 0, "Chardok");  // then one in 40
    in.exp[70].pct = 0.2;
    in.aa = {{c + 20 * M, 1}, {c + 40 * M, 1}, {c + 60 * M, 1}, {c + 90 * M, 1}};
    const LevelStats s = levelStats(in, c + 100 * M);
    CHECK(s.now.capped);
    CHECK(s.now.pctInto < 0 && !s.now.etaSecs && !s.now.killsToLevel);
    CHECK(s.now.aaTypicalSecs && *s.now.aaTypicalSecs == 20 * M);
    CHECK(std::abs(s.now.aaPctInto - 50) < 0.01);  // ten minutes since the last
    CHECK(s.now.aaEtaSecs && *s.now.aaEtaSecs == 10 * M);
    std::vector<LevelStats::Zone> cap;
    for (const auto& z : s.zones)
        if (z.band == kCapBand) cap.push_back(z);
    CHECK_EQ(cap.size(), size_t(2));
    if (cap.size() == 2) {
        CHECK_EQ(cap[0].zone, "Sebilis");
        CHECK(std::abs(cap[0].pctPerHour - 300) < 10);  // three points in the hour
    }
    // Overdue: no time given rather than a wrong one.
    grind(in, c + 100 * M, 30, M, 0, "Chardok");
    CHECK(!levelStats(in, c + 130 * M).now.aaEtaSecs);
}

// Before Kunark 50 was the cap: experience without a percent there is AA time, not slow levelling.
TEST(leveling_the_old_cap) {
    LevelInput in;
    in.dings = {{T0, 49}, {T0 + 3600, 50}};
    grind(in, T0 + 3600, 40, M, 0, "Hate");
    in.aa = {{T0 + 3600 + 20 * M, 1}};
    const LevelStats s = levelStats(in, T0 + 3600 + 40 * M);
    CHECK_EQ(s.zones.size(), size_t(1));
    if (!s.zones.empty()) CHECK_EQ(s.zones[0].band, kCapBand);
}

#include "check.h"
#include "core/Crawl.h"
#include "core/Raids.h"

using namespace eqb;

TEST(raid_tier_from_the_instance_name) {
    CHECK_EQ(raids::raidTier("Nagafen's Lair - Solo 4 (Refined)"), 4);
    CHECK_EQ(raids::raidTier("Chardok - Solo"), 0);
    CHECK_EQ(raids::raidTier("Chardok - Group 1 (Awakened)"), 1);
    CHECK_EQ(raids::raidTier("Nagafen's Lair 3 (Fused)"), -1);  // a crawl
    CHECK_EQ(raids::raidTier("Neriak - Commons"), -1);
}

TEST(raid_week_by_difficulty) {
    const int64_t w = 1'000'000;
    const std::string hate = "The Plane of Hate - Solo 4 (Refined)", sky = "The Skyfire Mountains - Solo 2 (Adaptive)";
    const std::vector<raids::Kill> kills = {
        {w - 50, "The Plane of Hate - Solo", "Innoruuk, the Prince of Hate"},  // last week
        {w + 10, hate, "Innoruuk`s Chosen"},
        {w + 11, hate, "Cleric of Innoruuk"},
        {w + 100, hate, "Innoruuk, the Prince of Hate"},
        {w + 120, "The Plane of Hate 4 (Refined)", "Innoruuk, the Prince of Hate"},  // not a raid
        {w + 200, "The Plane of Fear - Solo 3 (Fused)", "Cazic-Thule"},
        {w + 300, sky, "Severilous pet"},
        {w + 301, sky, "Severilous"},
        {w + 302, sky, "Talendor"},
    };
    const std::vector<raids::TaskEvent> tasks = {
        {w - 60, "Potential of the Void - Lord Nagafen - Weekly", "assigned"},
        {w - 55, "Potential of the Void - Lord Nagafen - Weekly", "updated"},  // last week's
        {w + 5, "Potential of the Void - Innoruuk - Weekly", "assigned"},
        {w + 100, "Potential of the Void - Innoruuk - Weekly", "updated"},
        {w + 150, "Fragment of the Void - Chardok Royals - Weekly", "assigned"},
        {w + 160, "Fragment of the Void - Chardok Royals - Weekly", "updated"},  // one of three
    };
    const raids::Week got = raids::week(kills, tasks, w);
    CHECK_EQ(got.potentials, 1);
    CHECK_EQ(got.fragments, 0);
    for (const auto& r : got.rows) {
        if (r.name == "Innoruuk") {
            CHECK_EQ(r.tiers[4].killed, 1);
            CHECK_EQ(r.tiers[4].last, w + 100);
            CHECK_EQ(r.tiers[0].killed, 0);
            CHECK_EQ(r.killsEver, 2);
            CHECK(r.taskDone && !r.taskHeld);
        } else if (r.name == "Cazic Thule") {
            CHECK_EQ(r.tiers[3].killed, 1);
        } else if (r.name == "Skyfire dragons") {
            CHECK_EQ(r.tiers[2].killed, 2);
            CHECK_EQ(r.tiers[2].missing, "Gorenaire");
        } else if (r.name == "Lord Nagafen") {
            CHECK(!r.taskDone && !r.taskHeld);
        } else if (r.name == "Chardok Royals") {
            CHECK(r.taskHeld && !r.taskDone);
        }
    }
}

TEST(crawl_motes_go_to_the_run_that_gave_them) {
    using namespace crawl;
    const std::string z = "Befallen 4 (Refined)";
    std::vector<Run> all = {{z, 1000, 2000, true, 2000, {}}, {z, 2300, 4000, true, 4000, {}}, {"Unrest", 5000, 5100, false, 0, {}}};
    std::vector<MoteLoot> loot = {
        {1500, z, "Mote of Major Potential", 1}, {2010, z, "Mote of Major Potential", 2}, {2011, z, "Fragment of Major Potential", 4},
        {2400, z, "Mote of Potential", 1},       {4000 + kChestTime + 1, z, "Mote of Potential", 9},  // too late
        {5050, "Unrest", "Mote of Potential", 1},  // not completed
    };
    const auto rows = moteRows(all, loot);
    CHECK_EQ(rows.size(), size_t(1));
    if (rows.empty()) return;
    CHECK_EQ(rows[0].runs, 2);
    CHECK_EQ(rows[0].seconds, 2700);
    CHECK_EQ(rows[0].best, 1000);
    CHECK_EQ(rows[0].motes, 4);
    CHECK_EQ(rows[0].fragments, 4);
    const auto by = motesByRun(all, loot);
    CHECK_EQ(by[0].size(), size_t(2));
    CHECK_EQ(by[1].size(), size_t(1));
}

// Legends' Veeshan's Peak is Venril Sathir's, with seven bosses. The one in Karnor's Castle isn't a raid.
TEST(raid_week_veeshans_peak) {
    const int64_t w = 1'000'000;
    const std::string peak = "Veeshan's Peak - Solo";
    std::vector<raids::Kill> kills = {{w + 1, "Karnor's Castle", "Venril Sathir"}};
    const auto row = [&] {
        for (const raids::Row& r : raids::week(kills, {}, w).rows)
            if (r.name == "Veeshan's Peak") return r;
        return raids::Row{};
    };
    CHECK_EQ(row().tiers[0].killed, 0);
    for (const char* boss : {"Drolvarg Scoundrel", "Venril`s Left Hand", "Venril Sathir", "Nexona", "Hoshkar", "Phara Dar"})
        kills.push_back({w + 10, peak, boss});
    CHECK_EQ(row().tiers[0].killed, 6);
    CHECK_EQ(row().tiers[0].missing, std::string("Commander Grimsnarl"));
    kills.push_back({w + 20, peak, "Commander Grimsnarl"});
    CHECK_EQ(row().tiers[0].killed, row().bossCount);
}

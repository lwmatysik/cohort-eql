// Spawn points from kills next to /locs.
#include "check.h"

#include "core/SpawnPoints.h"

using namespace eqb;

TEST(spawn_points_from_kills_near_locs) {
    const int64_t t = 1'790'000'000;
    std::vector<SpawnLoc> locs = {{t, 100, 100, 0}, {t + 400, 110, 95, 2}, {t + 800, 500, 500, 0}, {t + 2000, 105, 98, 60}};
    std::vector<SpawnKill> kills = {{t + 10, "orc pawn"},      // near the first /loc
                                    {t + 405, "orc pawn"},     // the second: same spot
                                    {t + 815, "a gnoll"},      // the third: elsewhere
                                    {t + 1500, "a bat"},       // no /loc near it in time
                                    {t + 2003, "orc pawn"}};   // same x, y but a floor up: its own point
    const auto pts = learnSpawnPoints(kills, locs);
    CHECK_EQ(pts.size(), size_t(3));
    if (pts.size() == 3) {
        CHECK_EQ(pts[0].kills, 2);
        CHECK_EQ(pts[0].mobs.at("orc pawn"), 2);
        CHECK(pts[0].x > 100 && pts[0].x < 110);  // between its two kills
        CHECK_EQ(pts[0].last, t + 405);
        CHECK_EQ(pts[1].mobs.count("a gnoll"), size_t(1));
        CHECK(pts[2].z > 50);
    }
    CHECK(learnSpawnPoints(kills, {}).empty());
}

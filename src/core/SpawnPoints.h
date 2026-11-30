#pragma once
// Spawn points learned from your log: a kill right after a /loc happened about where you stood, so
// kills near fresh /locs, gathered by place, are where mobs spawn. Only as good as your /locs - bind
// /loc to a key you press often. No Qt.
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace eqb {

struct SpawnKill {
    int64_t ts = 0;
    std::string mob;
};
struct SpawnLoc {
    int64_t ts = 0;
    float x = 0, y = 0, z = 0;  // map coordinates
};
struct SpawnPoint {
    float x = 0, y = 0, z = 0;
    std::map<std::string, int> mobs;  // what died here, how often
    int kills = 0;
    int64_t last = 0;  // the latest kill here
};

// Kills (one zone's) with a /loc no more than `before` seconds earlier or `after` later, at that
// /loc; within `radius` of each other (and 30 apart in height at most) they're one point.
std::vector<SpawnPoint> learnSpawnPoints(const std::vector<SpawnKill>& kills, std::vector<SpawnLoc> locs, int64_t before = 20,
                                         int64_t after = 5, float radius = 40);

}  // namespace eqb

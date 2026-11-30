#include "core/SpawnPoints.h"

#include <algorithm>
#include <cmath>

namespace eqb {

std::vector<SpawnPoint> learnSpawnPoints(const std::vector<SpawnKill>& kills, std::vector<SpawnLoc> locs, int64_t before,
                                         int64_t after, float radius) {
    std::vector<SpawnPoint> out;
    if (kills.empty() || locs.empty()) return out;
    std::sort(locs.begin(), locs.end(), [](const SpawnLoc& a, const SpawnLoc& b) { return a.ts < b.ts; });
    for (const SpawnKill& k : kills) {
        // The /loc nearest the kill in time, inside the window.
        auto it = std::lower_bound(locs.begin(), locs.end(), k.ts - before, [](const SpawnLoc& l, int64_t t) { return l.ts < t; });
        const SpawnLoc* best = nullptr;
        for (; it != locs.end() && it->ts <= k.ts + after; ++it)
            if (!best || std::llabs(it->ts - k.ts) < std::llabs(best->ts - k.ts)) best = &*it;
        if (!best) continue;
        SpawnPoint* near = nullptr;
        float nearD = radius * radius;
        for (SpawnPoint& p : out) {
            const float dx = p.x - best->x, dy = p.y - best->y;
            const float d = dx * dx + dy * dy;
            if (d <= nearD && std::fabs(p.z - best->z) <= 30) {
                near = &p;
                nearD = d;
            }
        }
        if (!near) {
            out.push_back({best->x, best->y, best->z, {}, 0, 0});
            near = &out.back();
        }
        // The point moves to the middle of its kills.
        const float n = static_cast<float>(near->kills);
        near->x = (near->x * n + best->x) / (n + 1);
        near->y = (near->y * n + best->y) / (n + 1);
        near->z = (near->z * n + best->z) / (n + 1);
        ++near->kills;
        ++near->mobs[k.mob];
        near->last = std::max(near->last, k.ts);
    }
    return out;
}

}  // namespace eqb

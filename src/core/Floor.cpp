#include "core/Floor.h"

#include <set>

#include <array>

#include <algorithm>
#include <cmath>
#include <unordered_set>


namespace eqb {

namespace {

constexpr float kSeal = 7;            // walls thickened by this much: gaps up to twice it are closed
constexpr float kCellsAcross = 320;   // the height grid: about this many cells across the zone,
constexpr float kCellMin = 6, kCellMax = 48;  // each this big
constexpr float kLevel = 2;           // heights this close make one panel
constexpr float kNoHeight = -1e30f;
constexpr float kHole = 120;
constexpr float kCrumb = 10;          // floor round each place you've stood
constexpr float kLevelApart = 16;     // floors at least this far apart in height can be split          // holes in a floor up to about this across are filled
constexpr float kMaxStep = 30;        // walls either side of a floor differ at most this in height,
constexpr float kSlope = 0.6f;        // plus a slope's worth over the distance between them (hills)
constexpr float kReach = 1e9f;        // no limit on how far a floor cell is from a wall (open land
                                      // has few map lines); open air is told apart by height below
constexpr float kOverReach = 300;     // ...but over a lower floor with walls this near on both sides
                                      // (a street, a room: not open land, where both are guesses), a
                                      // floor needs its own this near too. A zone's rim drawn high
                                      // (the Plane of Hate's, at 200) walls the whole city in; it
                                      // isn't a lid over it

int64_t snapKey(float x, float y) {
    return (static_cast<int64_t>(std::lround(x * 2)) << 32) ^ static_cast<int64_t>(static_cast<uint32_t>(std::lround(y * 2)));
}

// Inside vs outside, by flood fill: walls drawn into a fine grid (thickened, so doorway-sized
// gaps close), then everything reachable from the grid's border is outside. What the flood can't
// reach - rooms, corridors, the insides of furniture - is floor.
struct Enclosure {
    float x0 = 0, y0 = 0, cell = 4;
    int w = 0, h = 0;
    std::vector<uint8_t> g;  // 0 open, 1 wall, 2 outside

    Enclosure(const std::vector<WallLine>& walls, const std::vector<uint32_t>& use, float minX, float minY, float maxX, float maxY) {
        const float extent = std::max(maxX - minX, maxY - minY);
        cell = std::max(3.0f, extent / 1400);
        x0 = minX - 2 * cell, y0 = minY - 2 * cell;
        w = static_cast<int>((maxX - minX) / cell) + 5;
        h = static_cast<int>((maxY - minY) / cell) + 5;
        g.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
        const int r = std::max(1, static_cast<int>(std::ceil(kSeal / cell)));
        for (uint32_t i : use) {
            const WallLine& s = walls[i];
            const float len = std::hypot(s.x2 - s.x1, s.y2 - s.y1);
            const int steps = std::max(1, static_cast<int>(len / (cell * 0.5f)));
            for (int k = 0; k <= steps; ++k) {
                const float t = static_cast<float>(k) / static_cast<float>(steps);
                const int cx = static_cast<int>((s.x1 + (s.x2 - s.x1) * t - x0) / cell);
                const int cy = static_cast<int>((s.y1 + (s.y2 - s.y1) * t - y0) / cell);
                for (int dy = -r; dy <= r; ++dy)
                    for (int dx = -r; dx <= r; ++dx)
                        if (dx * dx + dy * dy <= r * r) set(cx + dx, cy + dy, 1);
            }
        }
        // Flood the outside in from the border.
        std::vector<int> stack;
        auto push = [&](int x, int y) {
            if (x < 0 || y < 0 || x >= w || y >= h) return;
            uint8_t& c = g[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)];
            if (c != 0) return;
            c = 2;
            stack.push_back(y * w + x);
        };
        for (int x = 0; x < w; ++x) push(x, 0), push(x, h - 1);
        for (int y = 0; y < h; ++y) push(0, y), push(w - 1, y);
        while (!stack.empty()) {
            const int p = stack.back();
            stack.pop_back();
            const int x = p % w, y = p / w;
            push(x + 1, y), push(x - 1, y), push(x, y + 1), push(x, y - 1);
        }
        // The thickening sticks out both sides of a wall. Split it down the middle: grown from the
        // open inside and from the outside at once, each band cell goes with whichever reaches it
        // first - so the floor stops at the wall line, not past it. (A sealed doorway has inside
        // on both sides: it stays floor.)
        std::vector<int> front;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const uint8_t c = g[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)];
                if (c != 0 && c != 2) continue;
                const int nb[4][2] = {{x + 1, y}, {x - 1, y}, {x, y + 1}, {x, y - 1}};
                for (const auto& n : nb)
                    if (n[0] >= 0 && n[1] >= 0 && n[0] < w && n[1] < h &&
                        g[static_cast<size_t>(n[1]) * static_cast<size_t>(w) + static_cast<size_t>(n[0])] == 1) {
                        front.push_back(y * w + x);
                        break;
                    }
            }
        // The outside claims no deeper than a wall's own thickening (r cells): a pocket full of
        // small lines - all thickening - isn't eaten from its mouth.
        std::vector<uint8_t> depth(g.size(), 0);
        for (size_t head = 0; head < front.size(); ++head) {
            const int p = front[head], x = p % w, y = p / w;
            const uint8_t side = g[static_cast<size_t>(p)] == 0 || g[static_cast<size_t>(p)] == 4 ? 4 : 3;  // 4 inner, 3 outer
            if (side == 3 && depth[static_cast<size_t>(p)] >= r) continue;
            const int nb[4][2] = {{x + 1, y}, {x - 1, y}, {x, y + 1}, {x, y - 1}};
            for (const auto& n : nb) {
                if (n[0] < 0 || n[1] < 0 || n[0] >= w || n[1] >= h) continue;
                const size_t q = static_cast<size_t>(n[1]) * static_cast<size_t>(w) + static_cast<size_t>(n[0]);
                if (g[q] != 1) continue;
                g[q] = side;
                depth[q] = static_cast<uint8_t>(std::min(255, depth[static_cast<size_t>(p)] + 1));
                front.push_back(n[1] * w + n[0]);
            }
        }
        for (auto& c : g)
            if (c == 4) c = 1;  // inner half: wall (floor may reach it)
            else if (c == 3) c = 2;  // outer half: outside
        // (Band cells reached from neither side - a wall with nothing either side - stay wall.)
    }
    void set(int x, int y, uint8_t v) {
        if (x >= 0 && y >= 0 && x < w && y < h) g[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] = v;
    }
    // 0 open and enclosed, 1 in a (thickened) wall, 2 outside.
    uint8_t state(float x, float y) const {
        const int cx = static_cast<int>((x - x0) / cell), cy = static_cast<int>((y - y0) / cell);
        if (cx < 0 || cy < 0 || cx >= w || cy >= h) return 2;
        return g[static_cast<size_t>(cy) * static_cast<size_t>(w) + static_cast<size_t>(cx)];
    }
    bool inside(float x, float y) const {
        const int cx = static_cast<int>((x - x0) / cell), cy = static_cast<int>((y - y0) / cell);
        if (cx < 0 || cy < 0 || cx >= w || cy >= h) return false;
        return g[static_cast<size_t>(cy) * static_cast<size_t>(w) + static_cast<size_t>(cx)] != 2;
    }
};



}  // namespace

FloorMesh buildFloor(const std::vector<WallLine>& input, const std::vector<std::pair<float, float>>& bandsIn, float gridStep,
                     int minVotes, const std::vector<std::array<float, 3>>& crumbs) {
    FloorMesh mesh;
    // The same wall is often drawn on several layers; twice would cancel out in the counting.
    std::vector<WallLine> walls;
    {
        // The wall itself is the key (both ends, either way round, and its height): a hash of them
        // could collide and quietly drop a different wall.
        std::set<std::array<int64_t, 3>> seen;
        for (const WallLine& s : input) {
            int64_t a = snapKey(s.x1, s.y1), b = snapKey(s.x2, s.y2);
            if (a == b) continue;
            if (a > b) std::swap(a, b);
            const int64_t z = std::lround((s.z1 + s.z2) / 2);  // stacked floors share outlines, not heights
            if (seen.insert({a, b, z}).second) walls.push_back(s);
        }
    }
    if (walls.empty()) return mesh;
    float minX = 1e30f, minY = 1e30f, maxX = -1e30f, maxY = -1e30f;
    for (const WallLine& s : walls) {
        minX = std::min({minX, s.x1, s.x2}), maxX = std::max({maxX, s.x1, s.x2});
        minY = std::min({minY, s.y1, s.y2}), maxY = std::max({maxY, s.y1, s.y2});
    }
    for (const auto& [px, py, pz] : crumbs) {  // where you've stood, even past the map's lines
        minX = std::min(minX, px - kCrumb), maxX = std::max(maxX, px + kCrumb);
        minY = std::min(minY, py - kCrumb), maxY = std::max(maxY, py + kCrumb);
    }
    auto bands = bandsIn;
    if (bands.empty()) bands.push_back({-1e30f, 1e30f});
    std::sort(bands.begin(), bands.end());  // lowest first: each floor knows what's under it
    std::vector<uint8_t> under;              // a lower band's floor with walls close by, by grid cell

    for (const auto& [lo, hi] : bands) {
        std::vector<uint32_t> use;
        for (uint32_t i = 0; i < walls.size(); ++i) {
            const float zm = (walls[i].z1 + walls[i].z2) / 2;
            if (zm >= lo - 2 && zm <= hi + 2) use.push_back(i);
        }
        if (use.size() < 3) continue;
        const Enclosure enclosed(walls, use, minX, minY, maxX, maxY);

        // A height grid: which cells are floor (enclosed), and each one's height - its nearest
        // wall's, spread out from the walls a cell at a time. No long triangles between distant
        // wall corners, so no wedges where they'd have joined two heights.
        const float extent = std::max(maxX - minX, maxY - minY);
        const float cell = std::clamp(extent / kCellsAcross, kCellMin, kCellMax);
        const int cols = static_cast<int>((maxX - minX) / cell) + 2, rows = static_cast<int>((maxY - minY) / cell) + 2;
        auto at = [&](int c, int r) { return static_cast<size_t>(r) * static_cast<size_t>(cols) + static_cast<size_t>(c); };
        std::vector<uint8_t> floor(static_cast<size_t>(cols) * static_cast<size_t>(rows), 0);
        under.resize(floor.size(), 0);
        std::vector<uint8_t> close(floor.size(), 0);  // walls within kOverReach on both sides: bit per axis
        for (int r = 0; r < rows; ++r)
            for (int c = 0; c < cols; ++c) {
                const float x = minX + (static_cast<float>(c) + 0.5f) * cell, y = minY + (static_cast<float>(r) + 0.5f) * cell;
                const float q = cell * 0.3f;  // the centre and four points around it
                float votes = 0;
                for (const auto& [dx, dy] : {std::pair{0.f, 0.f}, {-q, -q}, {q, -q}, {-q, q}, {q, q}}) {
                    const uint8_t st = enclosed.state(x + dx, y + dy);
                    votes += st != 2 ? 1.0f : 0.0f;
                }
                floor[at(c, r)] = votes >= static_cast<float>(minVotes + 1);  // of five
            }
        // Heights: the walls first (where a wall runs through a cell, the lowest wall there)...
        std::vector<float> z(floor.size(), kNoHeight);
        std::vector<int> dist(floor.size(), 0);  // how far from a wall, in cells
        const int maxSteps = static_cast<int>(std::min(30000.0f, std::max(1.0f, kReach / cell)));
        const int overSteps = std::max(1, static_cast<int>(kOverReach / cell));
        std::vector<int> queue;
        for (uint32_t i : use) {
            const WallLine& w = walls[i];
            const float len = std::hypot(w.x2 - w.x1, w.y2 - w.y1);
            const int steps = std::max(1, static_cast<int>(len / (cell * 0.5f)));
            for (int k = 0; k <= steps; ++k) {
                const float t = static_cast<float>(k) / static_cast<float>(steps);
                const int c = static_cast<int>((w.x1 + (w.x2 - w.x1) * t - minX) / cell);
                const int r = static_cast<int>((w.y1 + (w.y2 - w.y1) * t - minY) / cell);
                if (c < 0 || r < 0 || c >= cols || r >= rows) continue;
                float& h = z[at(c, r)];
                const float wz = w.z1 + (w.z2 - w.z1) * t;
                if (h == kNoHeight) queue.push_back(r * cols + c);
                if (h == kNoHeight || wz < h) h = wz;
            }
        }
        std::vector<float> zw;  // walls as the flood saw them (with doorways sealed): see below
        std::vector<uint8_t> enclosedCell;  // what the flood found enclosed, before the height rules
        // The walls either side along the axis where they agree best, and their mean: a floor
        // cell's height (better than its nearest wall's: in a courtyard at -12 beside a walkway
        // at 14, the cells by the walkway's edge are courtyard).
        std::vector<float> pairDiff(floor.size(), 1e30f), pairZ(floor.size(), kNoHeight);
        // Ground has walls on both sides - left and right, and ahead and behind; the air beside a
        // cliff or an island's edge has them on one side only. Four sweeps: how far the nearest
        // wall is in each direction, and its height.
        {
            // ...and at about the same height: a strip between a city wall and a rim 100 above it
            // (the Plane of Hate's) is walled both ways, but it's no floor.
            const int far = maxSteps + 1;
            std::vector<int> before(floor.size()), after(floor.size());
            std::vector<float> beforeZ(floor.size()), afterZ(floor.size());
            // Walls as the flood saw them: thickened, so doorway-sized gaps count as wall too, at
            // the height of the wall they continue (spread along the thickening from the lines).
            zw = z;
            {
                std::vector<int> band;
                for (int q = 0; q < cols * rows; ++q)
                    if (z[static_cast<size_t>(q)] != kNoHeight) band.push_back(q);
                for (size_t head = 0; head < band.size(); ++head) {
                    const int p = band[head], c = p % cols, r = p / cols;
                    const int next[4][2] = {{c + 1, r}, {c - 1, r}, {c, r + 1}, {c, r - 1}};
                    for (const auto& n : next) {
                        if (n[0] < 0 || n[1] < 0 || n[0] >= cols || n[1] >= rows) continue;
                        const size_t q = at(n[0], n[1]);
                        if (zw[q] != kNoHeight) continue;
                        const float x = minX + (static_cast<float>(n[0]) + 0.5f) * cell, y = minY + (static_cast<float>(n[1]) + 0.5f) * cell;
                        if (enclosed.state(x, y) != 1) continue;
                        zw[q] = zw[static_cast<size_t>(p)];
                        band.push_back(n[1] * cols + n[0]);
                    }
                }
            }
            auto isWall = [&](size_t q) { return zw[q] != kNoHeight; };
            for (int axis = 0; axis < 2; ++axis) {
                const int lines = axis == 0 ? rows : cols, len = axis == 0 ? cols : rows;
                for (int l = 0; l < lines; ++l) {
                    auto idx = [&](int k) { return axis == 0 ? at(k, l) : at(l, k); };
                    float wz = 0;
                    for (int k = 0, d = far; k < len; ++k) {
                        const size_t q = idx(k);
                        if (isWall(q)) wz = zw[q];
                        before[q] = d = isWall(q) ? 0 : std::min(far, d + 1);
                        beforeZ[q] = wz;
                    }
                    for (int k = len - 1, d = far; k >= 0; --k) {
                        const size_t q = idx(k);
                        if (isWall(q)) wz = zw[q];
                        after[q] = d = isWall(q) ? 0 : std::min(far, d + 1);
                        afterZ[q] = wz;
                    }
                }
                for (size_t q = 0; q < floor.size(); ++q)
                    if (before[q] <= maxSteps && after[q] <= maxSteps) {  // the floor's height: the pair that agrees best
                        const float diff = std::abs(beforeZ[q] - afterZ[q]);
                        if (diff < pairDiff[q]) pairDiff[q] = diff, pairZ[q] = (beforeZ[q] + afterZ[q]) / 2;
                    }
                for (size_t q = 0; q < floor.size(); ++q) {
                    if (before[q] <= overSteps && after[q] <= overSteps) close[q] |= static_cast<uint8_t>(1 << axis);
                    const int reach = under[q] ? overSteps : maxSteps;
                    if (before[q] <= reach && after[q] <= reach &&
                        std::abs(beforeZ[q] - afterZ[q]) <= kMaxStep + kSlope * static_cast<float>(before[q] + after[q]) * cell)
                        floor[q] |= static_cast<uint8_t>(2 << axis);  // walled both ways along this axis, at one height
                }
            }
            // Both axes: a strip under a rim is walled at one height lengthwise, not across.
            enclosedCell.assign(floor.size(), 0);
            for (size_t q = 0; q < floor.size(); ++q) {
                enclosedCell[q] = floor[q] & 1;
                floor[q] = (floor[q] & 1) && (floor[q] & 2) && (floor[q] & 4);
            }

        }
        // ...then outwards through the floor, nearest wall first.
        for (size_t head = 0; head < queue.size(); ++head) {
            const int p = queue[head], c = p % cols, r = p / cols;
            const float h = z[static_cast<size_t>(p)];
            if (dist[static_cast<size_t>(p)] >= maxSteps) continue;
            const int next[4][2] = {{c + 1, r}, {c - 1, r}, {c, r + 1}, {c, r - 1}};
            for (const auto& n : next) {
                if (n[0] < 0 || n[1] < 0 || n[0] >= cols || n[1] >= rows) continue;
                const size_t q = at(n[0], n[1]);
                // Through the floor, and through the walls' thickening (not floor itself, but a
                // room's height comes from its walls across it).
                if ((!floor[q] && zw[q] == kNoHeight) || z[q] != kNoHeight) continue;
                z[q] = h;
                dist[q] = dist[static_cast<size_t>(p)] + 1;
                queue.push_back(n[1] * cols + n[0]);
            }
        }
        for (size_t q = 0; q < floor.size(); ++q)
            if (floor[q] && zw[q] == kNoHeight && pairZ[q] != kNoHeight) z[q] = pairZ[q];
        // Two floors close together (Nektropos Castle's at -12 and 14) leave cells speckled between
        // them, each cell a tiny panel. Each cell takes the most common level around it (5x5).
        for (int pass = 0; pass < 2; ++pass) {
            std::vector<float> smooth = z;
            for (int r = 0; r < rows; ++r)
                for (int c = 0; c < cols; ++c) {
                    const size_t q = at(c, r);
                    if (!floor[q] || zw[q] != kNoHeight || z[q] == kNoHeight) continue;
                    float levels[25];
                    int counts[25], kinds = 0;
                    for (int dr = -2; dr <= 2; ++dr)
                        for (int dc = -2; dc <= 2; ++dc) {
                            const int cc = c + dc, rr = r + dr;
                            if (cc < 0 || rr < 0 || cc >= cols || rr >= rows) continue;
                            const size_t n = at(cc, rr);
                            if (!floor[n] || z[n] == kNoHeight) continue;
                            const float lv = std::round(z[n] / kLevel) * kLevel;
                            int k = 0;
                            while (k < kinds && levels[k] != lv) ++k;
                            if (k == kinds) levels[kinds] = lv, counts[kinds++] = 0;
                            ++counts[k];
                        }
                    int best = 0;
                    for (int k = 1; k < kinds; ++k)
                        if (counts[k] > counts[best]) best = k;
                    if (kinds > 0 && counts[best] > 1) smooth[q] = levels[best];
                }
            z.swap(smooth);
        }
        // Small holes in a floor are floor: a pillar or a stairwell's wall at another height
        // spoils the rule for the cells around it. A patch of enclosed cells that aren't floor, no
        // bigger than kHole, all of whose neighbours are floor at one level (a strip between a
        // city wall and a rim 100 above it isn't), is filled at that level.
        {
            const int maxHole = std::max(1, static_cast<int>(kHole * kHole / (cell * cell)));
            std::vector<uint8_t> seen(floor.size(), 0);
            std::vector<int> patch, stack;
            for (int start = 0; start < cols * rows; ++start) {
                const size_t s0 = static_cast<size_t>(start);
                if (floor[s0] || !enclosedCell[s0] || seen[s0]) continue;
                patch.clear();
                stack.assign(1, start);
                seen[s0] = 1;
                bool closed = true;
                float zlo = 1e30f, zhi = -1e30f;
                while (!stack.empty() && closed) {
                    const int p = stack.back();
                    stack.pop_back();
                    patch.push_back(p);
                    const int c = p % cols, r = p / cols;
                    const int next[4][2] = {{c + 1, r}, {c - 1, r}, {c, r + 1}, {c, r - 1}};
                    for (const auto& n : next) {
                        if (n[0] < 0 || n[1] < 0 || n[0] >= cols || n[1] >= rows) {
                            closed = false;
                            continue;
                        }
                        const size_t q = at(n[0], n[1]);
                        if (floor[q]) {  // the floor around it, and its level
                            if (z[q] != kNoHeight) zlo = std::min(zlo, z[q]), zhi = std::max(zhi, z[q]);
                            continue;
                        }
                        if (seen[q]) continue;
                        if (!enclosedCell[q]) {
                            closed = false;  // reaches the outside: an edge, not a hole
                            continue;
                        }
                        seen[q] = 1;
                        stack.push_back(n[1] * cols + n[0]);
                    }
                    if (static_cast<int>(patch.size()) > maxHole) closed = false;
                }
                if (!closed || zhi < zlo || zhi - zlo > kMaxStep) {
                    for (int p : stack) seen[static_cast<size_t>(p)] = 1;
                    continue;
                }
                const float level = (zlo + zhi) / 2;
                for (int p : patch) {
                    floor[static_cast<size_t>(p)] = 1;
                    z[static_cast<size_t>(p)] = level;
                }
            }
        }
        // Where you've stood (your /loc trail), there's floor at that height: a disc round each spot.
        {
            const int reach = std::max(1, static_cast<int>(std::ceil(kCrumb / cell)));
            for (const auto& [px, py, pz] : crumbs) {
                if (pz < lo - 2 || pz > hi + 2) continue;  // another floor's
                const int c0 = static_cast<int>((px - minX) / cell), r0 = static_cast<int>((py - minY) / cell);
                for (int dr = -reach; dr <= reach; ++dr)
                    for (int dc = -reach; dc <= reach; ++dc) {
                        const int c = c0 + dc, r = r0 + dr;
                        if (dc * dc + dr * dr > reach * reach || c < 0 || r < 0 || c >= cols || r >= rows) continue;
                        const size_t q = at(c, r);
                        if (floor[q] && z[q] != kNoHeight && std::abs(z[q] - pz) <= kMaxStep) continue;  // already right
                        floor[q] = 1;
                        z[q] = pz;
                    }
            }
        }
        // Panels: runs of floor at one height along a row, grown down over rows with the same run.
        std::vector<uint8_t> used(floor.size(), 0);
        auto level = [&](size_t q) { return std::round(z[q] / kLevel); };
        for (int r = 0; r < rows; ++r)
            for (int c = 0; c < cols; ++c) {
                const size_t q0 = at(c, r);
                if (!floor[q0] || used[q0] || z[q0] == kNoHeight) continue;
                const float lv = level(q0);
                int c1 = c;
                while (c1 + 1 < cols && floor[at(c1 + 1, r)] && !used[at(c1 + 1, r)] && z[at(c1 + 1, r)] != kNoHeight &&
                       level(at(c1 + 1, r)) == lv)
                    ++c1;
                int r1 = r;
                for (bool grow = true; grow && r1 + 1 < rows;) {
                    for (int k = c; k <= c1 && grow; ++k) {
                        const size_t q = at(k, r1 + 1);
                        grow = floor[q] && !used[q] && z[q] != kNoHeight && level(q) == lv;
                    }
                    if (grow) ++r1;
                }
                for (int rr = r; rr <= r1; ++rr)
                    for (int k = c; k <= c1; ++k) {
                        used[at(k, rr)] = 1;
                        if (close[at(k, rr)]) under[at(k, rr)] = 1;
                    }
                const float x0 = minX + static_cast<float>(c) * cell, x1 = minX + static_cast<float>(c1 + 1) * cell;
                const float y0 = minY + static_cast<float>(r) * cell, y1 = minY + static_cast<float>(r1 + 1) * cell;
                const float h = lv * kLevel;
                mesh.tris.push_back({{x0, x1, x1}, {y0, y0, y1}, {h, h, h}});
                mesh.tris.push_back({{x0, x1, x0}, {y0, y1, y1}, {h, h, h}});
            }
    }

    // The floor grid: lines x = k*step and y = k*step, cut to each triangle.
    mesh.gridStart.reserve(mesh.tris.size() + 1);
    for (const auto& t : mesh.tris) {
        mesh.gridStart.push_back(static_cast<uint32_t>(mesh.grid.size()));
        for (int axis = 0; axis < 2 && gridStep > 0; ++axis) {
            const auto& u = axis == 0 ? t.x : t.y;  // the coordinate held constant along a grid line
            const float ulo = std::min({u[0], u[1], u[2]}), uhi = std::max({u[0], u[1], u[2]});
            for (float g = std::ceil(ulo / gridStep) * gridStep; g < uhi; g += gridStep) {
                // Where the line u = g crosses the triangle's edges: two points.
                std::array<float, 3> hit[2];
                int n = 0;
                for (int c = 0; c < 3 && n < 2; ++c) {
                    const size_t a = static_cast<size_t>(c), b = static_cast<size_t>((c + 1) % 3);
                    if ((u[a] > g) == (u[b] > g)) continue;
                    const float s = (g - u[a]) / (u[b] - u[a]);
                    hit[n++] = {t.x[a] + (t.x[b] - t.x[a]) * s, t.y[a] + (t.y[b] - t.y[a]) * s, t.z[a] + (t.z[b] - t.z[a]) * s};
                }
                if (n == 2) mesh.grid.push_back({hit[0][0], hit[0][1], hit[0][2], hit[1][0], hit[1][1], hit[1][2]});
            }
        }
    }
    mesh.gridStart.push_back(static_cast<uint32_t>(mesh.grid.size()));

    // Cells for height lookups.
    mesh.originX = minX, mesh.originY = minY;
    mesh.cols = static_cast<int>((maxX - minX) / mesh.cellSize) + 1;
    mesh.rows = static_cast<int>((maxY - minY) / mesh.cellSize) + 1;
    mesh.cells.assign(static_cast<size_t>(mesh.cols) * static_cast<size_t>(mesh.rows), {});
    for (uint32_t i = 0; i < mesh.tris.size(); ++i) {
        const auto& t = mesh.tris[i];
        const int c0 = static_cast<int>((std::min({t.x[0], t.x[1], t.x[2]}) - minX) / mesh.cellSize);
        const int c1 = static_cast<int>((std::max({t.x[0], t.x[1], t.x[2]}) - minX) / mesh.cellSize);
        const int r0 = static_cast<int>((std::min({t.y[0], t.y[1], t.y[2]}) - minY) / mesh.cellSize);
        const int r1 = static_cast<int>((std::max({t.y[0], t.y[1], t.y[2]}) - minY) / mesh.cellSize);
        for (int r = std::max(0, r0); r <= std::min(mesh.rows - 1, r1); ++r)
            for (int c = std::max(0, c0); c <= std::min(mesh.cols - 1, c1); ++c)
                mesh.cells[static_cast<size_t>(r) * static_cast<size_t>(mesh.cols) + static_cast<size_t>(c)].push_back(i);
    }
    return mesh;
}

bool FloorMesh::heightAt(float x, float y, float nearZ, float below, float above, float* z) const {
    if (cells.empty()) return false;
    const int c = static_cast<int>((x - originX) / cellSize), r = static_cast<int>((y - originY) / cellSize);
    if (c < 0 || r < 0 || c >= cols || r >= rows) return false;
    bool found = false;
    float best = 1e30f;
    for (uint32_t i : cells[static_cast<size_t>(r) * static_cast<size_t>(cols) + static_cast<size_t>(c)]) {
        const Tri& t = tris[i];
        // Barycentric coordinates of (x, y).
        const float d = (t.y[1] - t.y[2]) * (t.x[0] - t.x[2]) + (t.x[2] - t.x[1]) * (t.y[0] - t.y[2]);
        if (std::abs(d) < 1e-6f) continue;
        const float a = ((t.y[1] - t.y[2]) * (x - t.x[2]) + (t.x[2] - t.x[1]) * (y - t.y[2])) / d;
        const float b = ((t.y[2] - t.y[0]) * (x - t.x[2]) + (t.x[0] - t.x[2]) * (y - t.y[2])) / d;
        const float g = 1 - a - b;
        if (a < -1e-4f || b < -1e-4f || g < -1e-4f) continue;
        const float h = a * t.z[0] + b * t.z[1] + g * t.z[2];
        if (h < nearZ - below || h > nearZ + above) continue;
        if (std::abs(h - nearZ) < best) best = std::abs(h - nearZ), *z = h, found = true;
    }
    return found;
}

}  // namespace eqb

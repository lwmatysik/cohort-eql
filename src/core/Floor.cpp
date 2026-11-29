#include "core/Floor.h"

#include <set>

#include <array>

#include <algorithm>
#include <cmath>
#include <unordered_set>

#include "core/Delaunay.h"

namespace eqb {

namespace {

constexpr float kSplit = 24;      // wall pieces at most this long, so triangles follow the walls
constexpr float kSeal = 7;        // walls thickened by this much: gaps up to twice it are closed
constexpr float kMaxSpread = 20;  // a triangle whose corners differ more spans two floors
constexpr float kMaxEdge = 600;   // longer edges bridge empty space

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
    }
    void set(int x, int y, uint8_t v) {
        if (x >= 0 && y >= 0 && x < w && y < h) g[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] = v;
    }
    bool inside(float x, float y) const {
        const int cx = static_cast<int>((x - x0) / cell), cy = static_cast<int>((y - y0) / cell);
        if (cx < 0 || cy < 0 || cx >= w || cy >= h) return false;
        return g[static_cast<size_t>(cy) * static_cast<size_t>(w) + static_cast<size_t>(cx)] != 2;
    }
};

}  // namespace

FloorMesh buildFloor(const std::vector<WallLine>& input, const std::vector<std::pair<float, float>>& bandsIn, float gridStep,
                     int minVotes) {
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
    auto bands = bandsIn;
    if (bands.empty()) bands.push_back({-1e30f, 1e30f});

    for (const auto& [lo, hi] : bands) {
        std::vector<uint32_t> use;
        for (uint32_t i = 0; i < walls.size(); ++i) {
            const float zm = (walls[i].z1 + walls[i].z2) / 2;
            if (zm >= lo - 2 && zm <= hi + 2) use.push_back(i);
        }
        if (use.size() < 3) continue;
        // Points: wall ends and pieces of long walls, one per spot.
        std::vector<double> xy;
        std::vector<float> zs;
        std::unordered_set<int64_t> have;
        auto add = [&](float x, float y, float z) {
            if (!have.insert(snapKey(x, y)).second) return;
            xy.push_back(x);
            xy.push_back(y);
            zs.push_back(z);
        };
        for (uint32_t i : use) {
            const WallLine& s = walls[i];
            const float len = std::hypot(s.x2 - s.x1, s.y2 - s.y1);
            const int pieces = std::max(1, static_cast<int>(std::ceil(len / kSplit)));
            for (int k = 0; k <= pieces; ++k) {
                const float t = static_cast<float>(k) / static_cast<float>(pieces);
                add(s.x1 + (s.x2 - s.x1) * t, s.y1 + (s.y2 - s.y1) * t, s.z1 + (s.z2 - s.z1) * t);
            }
        }
        const auto tri = delaunay(xy);
        const Enclosure enclosed(walls, use, minX, minY, maxX, maxY);
        for (size_t k = 0; k + 2 < tri.size(); k += 3) {
            FloorMesh::Tri t;
            for (int c = 0; c < 3; ++c) {
                const uint32_t p = tri[k + static_cast<size_t>(c)];
                t.x[static_cast<size_t>(c)] = static_cast<float>(xy[2 * p]);
                t.y[static_cast<size_t>(c)] = static_cast<float>(xy[2 * p + 1]);
                t.z[static_cast<size_t>(c)] = zs[p];
            }
            const float zlo = std::min({t.z[0], t.z[1], t.z[2]}), zhi = std::max({t.z[0], t.z[1], t.z[2]});
            if (zhi - zlo > kMaxSpread) continue;
            bool longEdge = false;
            for (int c = 0; c < 3; ++c) {
                const size_t a = static_cast<size_t>(c), b = static_cast<size_t>((c + 1) % 3);
                longEdge |= std::hypot(t.x[b] - t.x[a], t.y[b] - t.y[a]) > kMaxEdge;
            }
            if (longEdge) continue;
            // Inside if most of four sample points are: the centre, and a third of the way to each corner.
            const float cx = (t.x[0] + t.x[1] + t.x[2]) / 3, cy = (t.y[0] + t.y[1] + t.y[2]) / 3;
            int votes = enclosed.inside(cx, cy);
            for (size_t c = 0; c < 3; ++c) votes += enclosed.inside(cx + (t.x[c] - cx) / 3, cy + (t.y[c] - cy) / 3);
            if (votes < minVotes) continue;
            mesh.tris.push_back(t);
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

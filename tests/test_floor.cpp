#include <random>

#include <cstdio>

#include "check.h"
#include "core/Delaunay.h"

using namespace eqb;

TEST(delaunay_triangles_have_empty_circumcircles) {
    std::mt19937 rng(7);
    std::uniform_real_distribution<double> u(-500, 500);
    std::vector<double> xy;
    for (int i = 0; i < 400; ++i) xy.push_back(std::round(u(rng))), xy.push_back(std::round(u(rng)));  // integer grid: collinear runs too
    const auto t = delaunay(xy);
    CHECK(t.size() >= 3 * 600);  // ~2n triangles
    int bad = 0;
    for (size_t k = 0; k + 2 < t.size(); k += 3) {
        const double ax = xy[2 * t[k]], ay = xy[2 * t[k] + 1], bx = xy[2 * t[k + 1]], by = xy[2 * t[k + 1] + 1];
        const double cx = xy[2 * t[k + 2]], cy = xy[2 * t[k + 2] + 1];
        const double area = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
        if (area == 0) ++bad;
        // Circumcircle.
        const double d = 2 * (ax * (by - cy) + bx * (cy - ay) + cx * (ay - by));
        const double ux = ((ax * ax + ay * ay) * (by - cy) + (bx * bx + by * by) * (cy - ay) + (cx * cx + cy * cy) * (ay - by)) / d;
        const double uy = ((ax * ax + ay * ay) * (cx - bx) + (bx * bx + by * by) * (ax - cx) + (cx * cx + cy * cy) * (bx - ax)) / d;
        const double r2 = (ax - ux) * (ax - ux) + (ay - uy) * (ay - uy);
        for (size_t p = 0; p < xy.size() / 2; ++p) {
            if (p == t[k] || p == t[k + 1] || p == t[k + 2]) continue;
            const double dd = (xy[2 * p] - ux) * (xy[2 * p] - ux) + (xy[2 * p + 1] - uy) * (xy[2 * p + 1] - uy);
            if (dd < r2 * (1 - 1e-9) - 1e-6) ++bad;
        }
    }
    CHECK_EQ(bad, 0);
    // Too few points, or all on one line: nothing.
    CHECK(delaunay({0, 0, 1, 1}).empty());
    CHECK(delaunay({0, 0, 1, 1, 2, 2, 3, 3}).empty());
}

#include "core/Floor.h"

namespace {
void square(std::vector<WallLine>& w, float x0, float y0, float size, float z, float gap = 0) {
    w.push_back({x0, y0, z, x0 + size, y0, z});
    w.push_back({x0 + size, y0, z, x0 + size, y0 + size, z});
    w.push_back({x0 + size, y0 + size, z, x0, y0 + size, z});
    // The left wall, with a doorway in the middle when gap > 0.
    if (gap > 0) {
        w.push_back({x0, y0 + size, z, x0, y0 + size / 2 + gap / 2, z});
        w.push_back({x0, y0 + size / 2 - gap / 2, z, x0, y0, z});
    } else {
        w.push_back({x0, y0 + size, z, x0, y0, z});
    }
}
double area(const FloorMesh& m, float zlo, float zhi) {
    double a = 0;
    for (const auto& t : m.tris) {
        const float z = (t.z[0] + t.z[1] + t.z[2]) / 3;
        if (z < zlo || z > zhi) continue;
        a += std::abs((t.x[1] - t.x[0]) * (t.y[2] - t.y[0]) - (t.y[1] - t.y[0]) * (t.x[2] - t.x[0])) / 2;
    }
    return a;
}
}  // namespace

TEST(floor_fills_rooms_not_the_space_around_them) {
    std::vector<WallLine> w;
    square(w, 0, 0, 200, 0, 10);        // a room with a narrow opening (sealed by the thickened walls)
    square(w, 400, 0, 100, 0);          // a room off to the side: the gap between is rock
    square(w, 0, 0, 200, 100);          // a room stacked over the first
    const auto m = buildFloor(w, {{-10, 50}, {50, 150}});
    // Floors reach into the walls' thickening (which seals doorways) by a few units, as before:
    // a room of 200 comes out a little bigger, a narrow corridor keeps its floor.
    const double ground = area(m, -10, 50), upper = area(m, 50, 150);
    CHECK(std::abs(ground - (200.0 * 200 + 100.0 * 100)) < 0.12 * 50000);  // both ground rooms, nothing between
    CHECK(std::abs(upper - 200.0 * 200) < 0.12 * 40000);                     // the upper room, on its own floor
    float z = 0;
    CHECK(m.heightAt(100, 100, 2, 14, 8, &z) && std::abs(z) < 0.5f);          // walking the ground floor
    CHECK(m.heightAt(100, 100, 98, 14, 8, &z) && std::abs(z - 100) < 0.5f);   // and the upper one
    CHECK(!m.heightAt(300, 100, 0, 14, 8, &z));                               // no floor in the rock
    CHECK(!m.grid.empty());
}

TEST(floor_where_you_stood) {
    // A room on its own, and a spot out in the open no wall encloses: no floor there, from the walls.
    std::vector<WallLine> w;
    square(w, 0, 0, 200, 0);
    float z = 0;
    const auto plain = buildFloor(w, {});
    CHECK(!plain.heightAt(400, 100, 30, 14, 8, &z));
    // You stood there (a /loc at height 30): floor there now, at that height.
    const auto withCrumbs = buildFloor(w, {}, 24, 3, {{400, 100, 30}});
    CHECK(withCrumbs.heightAt(400, 100, 30, 14, 8, &z) && std::abs(z - 30) < 0.5f);
    CHECK(withCrumbs.heightAt(100, 100, 2, 14, 8, &z) && std::abs(z) < 0.5f);  // the room's floor unchanged
    // A crumb on another band's floor doesn't land on this one.
    const auto banded = buildFloor(w, {{-10, 20}}, 24, 3, {{400, 100, 80}});
    CHECK(!banded.heightAt(400, 100, 80, 14, 8, &z));
}

TEST(floor_no_lid_from_a_rim_drawn_high) {
    // A city at 100: its wall, and streets 80 wide between long walls. Round it all, a rim drawn at
    // 200 (the Plane of Hate's): walled both ways at 200 across the whole zone, but no floor - a
    // floor over the streets needs walls of its own nearby.
    std::vector<WallLine> w;
    square(w, 0, 0, 1200, 100);
    for (float x = 80; x < 1200; x += 80) w.push_back({x, 0, 100, x, 1200, 100});
    square(w, -60, -60, 1320, 200);
    const auto m = buildFloor(w, {{50, 150}, {150, 250}});
    float z = 0;
    CHECK(m.heightAt(620, 600, 98, 14, 8, &z) && std::abs(z - 100) < 0.5f);  // the street
    int lid = 0;
    for (float x = 40; x < 1200; x += 97)
        for (float y = 40; y < 1200; y += 97) lid += m.heightAt(x, y, 198, 14, 8, &z);
    CHECK_EQ(lid, 0);  // no lid anywhere over the city
    // (The strip between the city's wall and the rim, over nothing, may keep its floor.)
    CHECK(area(m, 150, 250) <= 1.1 * (1320.0 * 1320 - 1200.0 * 1200));
}

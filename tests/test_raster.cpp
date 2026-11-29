#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

#include "check.h"
#include "core/Raster.h"

using namespace eqb;

namespace {
struct Pt {
    double px, py;
    double x() const { return px; }
    double y() const { return py; }
};
struct Img {
    int w, h;
    std::vector<uint32_t> px;
    Img(int w_, int h_) : w(w_), h(h_), px(static_cast<size_t>(w_ * h_), 0) {}
    uint32_t at(int x, int y) const { return px[static_cast<size_t>(y * w + x)]; }
    int count(uint32_t c) const { return static_cast<int>(std::count(px.begin(), px.end(), c)); }
};
// Brute force: is the centre of pixel (x, y) inside the convex polygon (either winding)?
bool centreInside(const std::vector<Pt>& p, int x, int y) {
    const double cx = x + 0.5, cy = y + 0.5;
    int sign = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        const Pt& a = p[i];
        const Pt& b = p[(i + 1) % p.size()];
        const double c = (b.px - a.px) * (cy - a.py) - (b.py - a.py) * (cx - a.px);
        if (c == 0) continue;
        const int s = c > 0 ? 1 : -1;
        if (sign && s != sign) return false;
        sign = s;
    }
    return true;
}
}  // namespace

TEST(raster_fills_pixel_centres_of_a_rectangle) {
    Img img(20, 10);
    Raster r(img.px.data(), img.w, img.w, img.h);
    const Pt quad[] = {{2.2, 1.6}, {7.4, 1.6}, {7.4, 5.5}, {2.2, 5.5}};  // centres 2.5..6.5 x 2.5..4.5 inside
    r.fillConvex(quad, 4, 7);
    CHECK_EQ(img.count(7), 5 * 3);
    CHECK_EQ(img.at(2, 2), 7u);
    CHECK_EQ(img.at(6, 4), 7u);
    CHECK_EQ(img.at(7, 2), 0u);
    CHECK_EQ(img.at(2, 5), 0u);
}

TEST(raster_matches_brute_force_on_random_triangles) {
    std::mt19937 rng(11);
    std::uniform_real_distribution<double> u(-10, 50);
    int wrong = 0;
    for (int t = 0; t < 300; ++t) {
        Img img(40, 40);
        Raster r(img.px.data(), img.w, img.w, img.h);
        const std::vector<Pt> tri = {{u(rng), u(rng)}, {u(rng), u(rng)}, {u(rng), u(rng)}};
        r.fillConvex(tri.data(), 3, 1);
        for (int y = 0; y < img.h; ++y)
            for (int x = 0; x < img.w; ++x) {
                // Pixels whose centre sits exactly on an edge may go either way; skip those.
                bool onEdge = false;
                for (size_t i = 0; i < 3; ++i) {
                    const Pt& a = tri[i];
                    const Pt& b = tri[(i + 1) % 3];
                    const double c = (b.px - a.px) * (y + 0.5 - a.py) - (b.py - a.py) * (x + 0.5 - a.px);
                    if (std::abs(c) < 1e-6 * (std::abs(b.px - a.px) + std::abs(b.py - a.py) + 1)) onEdge = true;
                }
                if (!onEdge && (img.at(x, y) == 1) != centreInside(tri, x, y)) ++wrong;
            }
    }
    CHECK_EQ(wrong, 0);
}

TEST(raster_survives_huge_and_offscreen_coordinates) {
    // A near-plane-clipped wall projects to coordinates far off screen.
    Img img(32, 16);
    Raster r(img.px.data(), img.w, img.w, img.h);
    const Pt big[] = {{-1e8, -5e7}, {3e8, 8.0}, {-2e7, 4e9}};
    r.fillConvex(big, 3, 5);
    CHECK(img.count(5) > 0);
    const Pt away[] = {{100, 100}, {120, 100}, {110, 130}};
    r.fillConvex(away, 3, 9);
    CHECK_EQ(img.count(9), 0);
    r.line(-1e9, -1e9, 1e9, 1e9, 3);  // through the corner, both ends far away
    CHECK(img.count(3) > 0);
    r.line(-50, 40, 80, 40, 4);  // entirely below
    CHECK_EQ(img.count(4), 0);
}

TEST(raster_lines_are_connected_and_end_where_they_should) {
    Img img(30, 30);
    Raster r(img.px.data(), img.w, img.w, img.h);
    r.line(2.5, 3.5, 20.5, 3.5, 1);  // horizontal: pixels 2..20 on row 3
    CHECK_EQ(img.count(1), 19);
    CHECK_EQ(img.at(2, 3), 1u);
    CHECK_EQ(img.at(20, 3), 1u);
    r.line(5.5, 25.5, 25.5, 10.5, 2);  // shallow diagonal: one pixel per column, 8-connected
    int cols = 0, prevY = -1;
    bool connected = true;
    for (int x = 5; x <= 25; ++x) {
        int hits = 0, y0 = -1;
        for (int y = 0; y < img.h; ++y)
            if (img.at(x, y) == 2) ++hits, y0 = y;
        cols += hits == 1;
        if (prevY >= 0 && std::abs(y0 - prevY) > 1) connected = false;
        prevY = y0;
    }
    CHECK_EQ(cols, 21);
    CHECK(connected);
    CHECK_EQ(img.at(5, 25), 2u);
    CHECK_EQ(img.at(25, 10), 2u);
}

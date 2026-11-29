#include "core/Delaunay.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace eqb {

namespace {

constexpr double kEps = std::numeric_limits<double>::epsilon();

double dist2(double ax, double ay, double bx, double by) {
    const double dx = ax - bx, dy = ay - by;
    return dx * dx + dy * dy;
}

// True when p, q, r turn clockwise (the convention the sweep below is written in).
bool orient(double px, double py, double qx, double qy, double rx, double ry) {
    return (qy - py) * (rx - qx) - (qx - px) * (ry - qy) < 0;
}

bool inCircle(double ax, double ay, double bx, double by, double cx, double cy, double px, double py) {
    const double dx = ax - px, dy = ay - py, ex = bx - px, ey = by - py, fx = cx - px, fy = cy - py;
    const double ap = dx * dx + dy * dy, bp = ex * ex + ey * ey, cp = fx * fx + fy * fy;
    return dx * (ey * cp - bp * fy) - dy * (ex * cp - bp * fx) + ap * (ex * fy - ey * fx) < 0;
}

double circumradius2(double ax, double ay, double bx, double by, double cx, double cy) {
    const double dx = bx - ax, dy = by - ay, ex = cx - ax, ey = cy - ay;
    const double bl = dx * dx + dy * dy, cl = ex * ex + ey * ey, den = dx * ey - dy * ex;
    if (den == 0) return std::numeric_limits<double>::infinity();
    const double d = 0.5 / den, x = (ey * bl - dy * cl) * d, y = (dx * cl - ex * bl) * d;
    return x * x + y * y;
}

void circumcenter(double ax, double ay, double bx, double by, double cx, double cy, double& ox, double& oy) {
    const double dx = bx - ax, dy = by - ay, ex = cx - ax, ey = cy - ay;
    const double bl = dx * dx + dy * dy, cl = ex * ex + ey * ey, d = 0.5 / (dx * ey - dy * ex);
    ox = ax + (ey * bl - dy * cl) * d;
    oy = ay + (dx * cl - ex * bl) * d;
}

// Monotone in the angle of (dx, dy), cheap: for the hull's angular hash.
double pseudoAngle(double dx, double dy) {
    const double p = dx / (std::abs(dx) + std::abs(dy));
    return (dy > 0 ? 3 - p : 1 + p) / 4;
}

struct Sweep {
    const std::vector<double>& c;
    std::vector<uint32_t> tri;
    std::vector<int32_t> half;  // the opposite half-edge, -1 on the hull
    std::vector<uint32_t> hullPrev, hullNext, hullTri;
    std::vector<int32_t> hullHash;
    size_t hashSize = 0;
    double cx = 0, cy = 0;
    uint32_t hullStart = 0;
    std::vector<uint32_t> stack;

    explicit Sweep(const std::vector<double>& coords) : c(coords) {}

    double X(uint32_t i) const { return c[2 * i]; }
    double Y(uint32_t i) const { return c[2 * i + 1]; }

    size_t hashKey(double x, double y) const {
        return static_cast<size_t>(std::floor(pseudoAngle(x - cx, y - cy) * static_cast<double>(hashSize))) % hashSize;
    }
    void link(size_t a, int32_t b) {
        half[a] = b;
        if (b != -1) half[static_cast<size_t>(b)] = static_cast<int32_t>(a);
    }
    uint32_t addTriangle(uint32_t i0, uint32_t i1, uint32_t i2, int32_t a, int32_t b, int32_t cc) {
        const auto t = static_cast<uint32_t>(tri.size());
        tri.push_back(i0);
        tri.push_back(i1);
        tri.push_back(i2);
        half.resize(tri.size(), -1);
        link(t, a);
        link(t + 1, b);
        link(t + 2, cc);
        return t;
    }

    // Flip edge `a` and its neighbours until the Delaunay condition holds around them.
    uint32_t legalize(uint32_t a) {
        size_t sp = 0;
        uint32_t ar = 0;
        stack.clear();
        while (true) {
            const int32_t b = half[a];
            const uint32_t a0 = a - a % 3;
            ar = a0 + (a + 2) % 3;
            if (b == -1) {  // a hull edge: nothing on the other side
                if (sp == 0) break;
                a = stack[--sp];
                continue;
            }
            const auto bu = static_cast<uint32_t>(b);
            const uint32_t b0 = bu - bu % 3;
            const uint32_t al = a0 + (a + 1) % 3;
            const uint32_t bl = b0 + (bu + 2) % 3;
            const uint32_t p0 = tri[ar], pr = tri[a], pl = tri[al], p1 = tri[bl];
            if (inCircle(X(p0), Y(p0), X(pr), Y(pr), X(pl), Y(pl), X(p1), Y(p1))) {
                tri[a] = p1;
                tri[bu] = p0;
                const int32_t hbl = half[bl];
                if (hbl == -1) {  // the flipped edge was on the hull: fix the hull's reference to it
                    uint32_t e = hullStart;
                    do {
                        if (hullTri[e] == bl) {
                            hullTri[e] = a;
                            break;
                        }
                        e = hullPrev[e];
                    } while (e != hullStart);
                }
                link(a, hbl);
                link(bu, half[ar]);
                link(ar, static_cast<int32_t>(bl));
                const uint32_t br = b0 + (bu + 1) % 3;
                if (sp < stack.size()) stack[sp] = br;
                else stack.push_back(br);
                ++sp;
            } else {
                if (sp == 0) break;
                a = stack[--sp];
            }
        }
        return ar;
    }

    void run() {
        const auto n = static_cast<uint32_t>(c.size() / 2);
        if (n < 3) return;
        double minX = 1e300, minY = 1e300, maxX = -1e300, maxY = -1e300;
        for (uint32_t i = 0; i < n; ++i) {
            minX = std::min(minX, X(i)), maxX = std::max(maxX, X(i));
            minY = std::min(minY, Y(i)), maxY = std::max(maxY, Y(i));
        }
        const double mx = (minX + maxX) / 2, my = (minY + maxY) / 2;
        // Seed triangle: the point nearest the middle, its nearest neighbour, and the point
        // making the smallest circle with them.
        uint32_t i0 = 0, i1 = 0, i2 = 0;
        double best = 1e300;
        for (uint32_t i = 0; i < n; ++i)
            if (const double d = dist2(mx, my, X(i), Y(i)); d < best) best = d, i0 = i;
        best = 1e300;
        for (uint32_t i = 0; i < n; ++i)
            if (const double d = dist2(X(i0), Y(i0), X(i), Y(i)); i != i0 && d > 0 && d < best) best = d, i1 = i;
        best = std::numeric_limits<double>::infinity();
        for (uint32_t i = 0; i < n; ++i) {
            if (i == i0 || i == i1) continue;
            const double r = circumradius2(X(i0), Y(i0), X(i1), Y(i1), X(i), Y(i));
            if (r < best) best = r, i2 = i;
        }
        if (!std::isfinite(best)) return;  // every point on one line
        if (orient(X(i0), Y(i0), X(i1), Y(i1), X(i2), Y(i2))) std::swap(i1, i2);
        circumcenter(X(i0), Y(i0), X(i1), Y(i1), X(i2), Y(i2), cx, cy);

        std::vector<uint32_t> ids(n);
        std::iota(ids.begin(), ids.end(), 0u);
        std::vector<double> d(n);
        for (uint32_t i = 0; i < n; ++i) d[i] = dist2(X(i), Y(i), cx, cy);
        std::sort(ids.begin(), ids.end(), [&](uint32_t a, uint32_t b) { return d[a] < d[b]; });

        hashSize = static_cast<size_t>(std::ceil(std::sqrt(static_cast<double>(n))));
        hullPrev.assign(n, 0);
        hullNext.assign(n, 0);
        hullTri.assign(n, 0);
        hullHash.assign(hashSize, -1);
        tri.reserve(static_cast<size_t>(std::max<int64_t>(2 * static_cast<int64_t>(n) - 5, 0)) * 3);
        half.reserve(tri.capacity());

        hullStart = i0;
        hullNext[i0] = hullPrev[i2] = i1;
        hullNext[i1] = hullPrev[i0] = i2;
        hullNext[i2] = hullPrev[i1] = i0;
        hullTri[i0] = 0, hullTri[i1] = 1, hullTri[i2] = 2;
        hullHash[hashKey(X(i0), Y(i0))] = static_cast<int32_t>(i0);
        hullHash[hashKey(X(i1), Y(i1))] = static_cast<int32_t>(i1);
        hullHash[hashKey(X(i2), Y(i2))] = static_cast<int32_t>(i2);
        addTriangle(i0, i1, i2, -1, -1, -1);

        double xp = 0, yp = 0;
        for (size_t k = 0; k < ids.size(); ++k) {
            const uint32_t i = ids[k];
            const double x = X(i), y = Y(i);
            if (k > 0 && std::abs(x - xp) <= kEps && std::abs(y - yp) <= kEps) continue;  // duplicate
            xp = x, yp = y;
            if (i == i0 || i == i1 || i == i2) continue;

            // A hull edge this point can see, found through the angular hash.
            uint32_t start = 0;
            const size_t key = hashKey(x, y);
            for (size_t j = 0; j < hashSize; ++j) {
                const int32_t s = hullHash[(key + j) % hashSize];
                if (s != -1 && static_cast<uint32_t>(s) != hullNext[static_cast<uint32_t>(s)]) {
                    start = static_cast<uint32_t>(s);
                    break;
                }
            }
            start = hullPrev[start];
            uint32_t e = start, q = 0;
            bool found = true;
            while (q = hullNext[e], !orient(x, y, X(e), Y(e), X(q), Y(q))) {
                e = q;
                if (e == start) {
                    found = false;
                    break;
                }
            }
            if (!found) continue;  // a near-duplicate: skip it

            uint32_t t = addTriangle(e, i, hullNext[e], -1, -1, static_cast<int32_t>(hullTri[e]));
            hullTri[i] = legalize(t + 2);
            hullTri[e] = t;

            uint32_t nn = hullNext[e];  // walk forward along the hull
            while (q = hullNext[nn], orient(x, y, X(nn), Y(nn), X(q), Y(q))) {
                t = addTriangle(nn, i, q, static_cast<int32_t>(hullTri[i]), -1, static_cast<int32_t>(hullTri[nn]));
                hullTri[i] = legalize(t + 2);
                hullNext[nn] = nn;  // removed from the hull
                nn = q;
            }
            if (e == start) {  // and backward
                while (q = hullPrev[e], orient(x, y, X(q), Y(q), X(e), Y(e))) {
                    t = addTriangle(q, i, e, -1, static_cast<int32_t>(hullTri[e]), static_cast<int32_t>(hullTri[q]));
                    legalize(t + 2);
                    hullTri[q] = t;
                    hullNext[e] = e;
                    e = q;
                }
            }
            hullStart = hullPrev[i] = e;
            hullNext[e] = hullPrev[nn] = i;
            hullNext[i] = nn;
            hullHash[hashKey(x, y)] = static_cast<int32_t>(i);
            hullHash[hashKey(X(e), Y(e))] = static_cast<int32_t>(e);
        }
    }
};

}  // namespace

std::vector<uint32_t> delaunay(const std::vector<double>& xy) {
    Sweep s(xy);
    s.run();
    return std::move(s.tri);
}

}  // namespace eqb

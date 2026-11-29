#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace eqb {

// A tiny software rasteriser into a 32-bit pixel buffer: flat convex fills and 1-pixel lines.
// The 3D map's solid view draws ~16,000 panels a frame; QPainter's general polygon and line
// paths spent most of that on per-call setup, this spends it on pixels.
class Raster {
public:
    // `stride` in pixels. The buffer must outlive the Raster.
    Raster(uint32_t* px, ptrdiff_t stride, int w, int h) : px_(px), stride_(stride), w_(w), h_(h) {}

    // The pixels whose centres fall inside a convex polygon (QPainter's unantialiased rule).
    // `P` has x() and y() (QPointF, or anything like it). Coordinates may lie far off the buffer.
    template <class P>
    void fillConvex(const P* p, int n, uint32_t rgb) {
        if (n < 3) return;
        double ymin = p[0].y(), ymax = ymin;
        for (int i = 1; i < n; ++i) ymin = std::min<double>(ymin, p[i].y()), ymax = std::max<double>(ymax, p[i].y());
        const int r0 = std::max(0, firstAt(ymin)), r1 = std::min(h_, firstAt(ymax));  // rows [r0, r1)
        if (r0 >= r1) return;
        const auto rows = static_cast<size_t>(r1 - r0);
        lo_.assign(rows, 1e30);
        hi_.assign(rows, -1e30);
        // Each edge marks where it crosses the centres of the rows it spans; the polygon being
        // convex, a row's span runs from its leftmost crossing to its rightmost.
        for (int i = 0; i < n; ++i) {
            const double ax = p[i].x(), ay = p[i].y(), bx = p[(i + 1) % n].x(), by = p[(i + 1) % n].y();
            if (ay == by) continue;
            const double tx = ay < by ? ax : bx, ty = std::min(ay, by), ux = ay < by ? bx : ax, uy = std::max(ay, by);
            const int e0 = std::max(r0, firstAt(ty)), e1 = std::min(r1, firstAt(uy));
            if (e0 >= e1) continue;
            const double dxdy = (ux - tx) / (uy - ty);
            double x = tx + (e0 + 0.5 - ty) * dxdy;
            for (int r = e0; r < e1; ++r, x += dxdy) {
                const auto k = static_cast<size_t>(r - r0);
                lo_[k] = std::min(lo_[k], x);
                hi_[k] = std::max(hi_[k], x);
            }
        }
        for (size_t k = 0; k < rows; ++k) {
            if (lo_[k] > hi_[k]) continue;
            const int x0 = std::max(0, firstAt(lo_[k])), x1 = std::min(w_, firstAt(hi_[k]));
            if (x0 < x1) std::fill_n(px_ + (r0 + static_cast<ptrdiff_t>(k)) * stride_ + x0, x1 - x0, rgb);
        }
    }

    // A 1-pixel line (Bresenham), both ends included, clipped to the buffer first (Liang-Barsky).
    void line(double x0, double y0, double x1, double y1, uint32_t rgb) {
        const double dx = x1 - x0, dy = y1 - y0;
        double t0 = 0, t1 = 1;
        auto clip = [&](double p, double q) {
            if (p == 0) return q >= 0;
            const double r = q / p;
            if (p < 0) {
                if (r > t1) return false;
                t0 = std::max(t0, r);
            } else {
                if (r < t0) return false;
                t1 = std::min(t1, r);
            }
            return true;
        };
        const double W = w_ - 1e-6, H = h_ - 1e-6;
        if (!clip(-dx, x0) || !clip(dx, W - x0) || !clip(-dy, y0) || !clip(dy, H - y0)) return;
        int ax = pix(x0 + t0 * dx, w_), ay = pix(y0 + t0 * dy, h_);
        const int bx = pix(x0 + t1 * dx, w_), by = pix(y0 + t1 * dy, h_);
        const int sx = ax < bx ? 1 : -1, sy = ay < by ? 1 : -1;
        const int ex = std::abs(bx - ax), ey = -std::abs(by - ay);
        int err = ex + ey;
        while (true) {
            px_[ay * stride_ + ax] = rgb;
            if (ax == bx && ay == by) break;
            const int e2 = 2 * err;
            if (e2 >= ey) err += ey, ax += sx;
            if (e2 <= ex) err += ex, ay += sy;
        }
    }

private:
    // The first pixel row (or column) whose centre is at or past `v`.
    static int firstAt(double v) { return static_cast<int>(std::ceil(std::clamp(v, -1e9, 1e9) - 0.5)); }
    static int pix(double v, int n) { return std::clamp(static_cast<int>(std::floor(v)), 0, n - 1); }

    uint32_t* px_;
    ptrdiff_t stride_;
    int w_, h_;
    std::vector<double> lo_, hi_;
};

}  // namespace eqb

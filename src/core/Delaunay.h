#pragma once
#include <cstdint>
#include <vector>

namespace eqb {

// Delaunay triangulation of 2D points: a sweep-hull algorithm (the approach of Mapbox's
// Delaunator) - sort points by distance from a seed triangle, grow a convex hull outward, and
// flip edges until every triangle's circumcircle is empty. O(n log n) in practice.
//
// `xy` is x0, y0, x1, y1, ...; the result is point indices, three per triangle, counter-
// clockwise. Duplicate points are skipped. Fewer than three non-collinear points: no triangles.
std::vector<uint32_t> delaunay(const std::vector<double>& xy);

}  // namespace eqb

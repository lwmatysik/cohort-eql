#pragma once
#include <array>
#include <cstdint>
#include <utility>
#include <vector>

namespace eqb {

// Floors for a zone map, which only has walls: triangulate the wall ends (Delaunay, per height
// band), keep the triangles that are inside the walls (rays cast four ways, counting the walls at
// that height they cross; odd = inside, majority wins so a doorway gap can't fool it), drop the
// ones spanning floors. Each corner keeps its wall's height, so ramps and stairs come out sloped.
struct FloorMesh {
    struct Tri {
        std::array<float, 3> x, y, z;
    };
    std::vector<Tri> tris;
    // A floor grid, cut to the triangles: (x1, y1, z1, x2, y2, z2), and the first grid line of
    // each triangle (gridStart[i]..gridStart[i+1]) so it can be drawn with its triangle.
    std::vector<std::array<float, 6>> grid;
    std::vector<uint32_t> gridStart;

    // The floor height under (x, y) nearest `nearZ` within [nearZ - below, nearZ + above].
    bool heightAt(float x, float y, float nearZ, float below, float above, float* z) const;
    std::vector<std::vector<uint32_t>> cells;  // triangles by grid cell, for heightAt
    float cellSize = 64, originX = 0, originY = 0;
    int cols = 0, rows = 0;
};

struct WallLine {
    float x1, y1, z1, x2, y2, z2;
};

// `bands`: height ranges triangulated separately (stacked floors); empty = one band.
// `minVotes`: how many of the four rays must agree a triangle is inside.
FloorMesh buildFloor(const std::vector<WallLine>& walls, const std::vector<std::pair<float, float>>& bands, float gridStep = 24,
                     int minVotes = 3);

}  // namespace eqb

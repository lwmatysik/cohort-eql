#pragma once
#include <array>
#include <cstdint>
#include <utility>
#include <vector>

namespace eqb {

// Floors for a zone map, which only has walls. Per height band: what the walls enclose (a flood
// from the map's edge, with doorway-sized gaps sealed), on a grid of about 320 cells across; each
// floor cell takes the height of its nearest wall; runs of cells at one height become flat
// panels (two triangles each). A grid rather than triangles between wall corners: those spanned
// open floor between walls at different heights and had to be dropped, leaving black wedges.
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
// `minVotes`: of four points around a cell's centre (and the centre), how many past this must be
// enclosed for the cell to be floor.
// `crumbs`: places you've stood (x, y, z: your /loc trail, in the walls' coordinates). The floor is
// a guess from the walls; where you stood, there's floor at that height whatever the guess says.
FloorMesh buildFloor(const std::vector<WallLine>& walls, const std::vector<std::pair<float, float>>& bands, float gridStep = 24,
                     int minVotes = 3, const std::vector<std::array<float, 3>>& crumbs = {});

}  // namespace eqb

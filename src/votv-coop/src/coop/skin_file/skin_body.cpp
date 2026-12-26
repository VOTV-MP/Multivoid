// coop/skin_file/skin_body.cpp -- see skin_body.h. The outline is in whole numbers, so every PC draws the same one: a
// grid of 2 cm cells, x and y from -192 to 192 cm, z from -48 to 240 cm; in each cell one sample point; a cell is
// covered from a side when a triangle facing that side holds its sample point. The sides are along y (seen in x, z),
// along x (in y, z) and along z (in x, y), each both ways. Every division rounds down, for negative numbers too.

#include "skin_body.h"

#include <algorithm>
#include <bitset>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace coop::skin_file {

namespace {

constexpr int64_t kCell = 2 * kUnitsPerCm;
constexpr int kColumns = 192, kRows = 144;
constexpr int kFirstColumn = -kColumns / 2;   // the cell of x = 0 is -kFirstColumn
constexpr int kFirstHeight = -24;             // z starts at -48 cm
constexpr int kWorkMax = 3000000;             // cells visited in all
constexpr int64_t kCoreDepth = 30 * kUnitsPerCm;
constexpr size_t kWallCells = 4100;           // 1.64 m2
constexpr double kSurfaceMaxCm2 = 15.2e4;     // 15.2 m2
constexpr double kLeanMaxCm = 57.0;

using Cells = std::bitset<kColumns * kRows>;

int64_t FloorDiv(int64_t a, int64_t b) {
    const int64_t q = a / b;
    return (a % b != 0 && (a < 0) != (b < 0)) ? q - 1 : q;
}

// The sample point of every cell of the three views' rows, two bytes (0..127 across, 0..127 up) a cell: splitmix64 from
// the seed's first 8 bytes.
std::vector<uint8_t> DrawSamples(const uint8_t seed[32]) {
    uint64_t state = 0;
    for (int i = 7; i >= 0; --i) state = (state << 8) | seed[i];
    std::vector<uint8_t> samples(static_cast<size_t>(3) * kRows * kColumns * 2);
    for (size_t i = 0; i < samples.size(); i += 2) {
        state += 0x9E3779B97F4A7C15ull;
        uint64_t z = state;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        z ^= z >> 31;
        samples[i] = static_cast<uint8_t>(z & 127);
        samples[i + 1] = static_cast<uint8_t>((z >> 7) & 127);
    }
    return samples;
}

struct Edge {
    int64_t xa, ya, xb, yb;
};

// Draws the six sides' outlines into `side`, and into `core` what the four upright sides cover within 30 cm of the axis
// in depth. False when over kWorkMax cells were visited: the count is tested as it grows.
bool Outline(const std::vector<Point>& points, const std::vector<Triangle>& triangles,
             const std::vector<uint8_t>& samples, std::vector<Cells>& side, std::vector<Cells>& core, int& visited) {
    struct View {
        int across, up, deep, firstRow;
    };
    constexpr View kViews[3] = {{0, 2, 1, kFirstHeight}, {1, 2, 0, kFirstHeight}, {0, 1, 2, -kRows / 2}};
    for (int axis = 0; axis < 3; ++axis) {
        const View& view = kViews[axis];
        for (const Triangle& t : triangles) {
            int64_t x[3], y[3], w[3];
            for (int i = 0; i < 3; ++i) {
                const Point& p = points[t[i]];
                const int64_t at[3] = {p.x, p.y, p.z};
                x[i] = at[view.across] - kFirstColumn * kCell;
                y[i] = at[view.up] - view.firstRow * kCell;
                w[i] = at[view.deep];
            }
            const int64_t d = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
            if (d == 0) continue;
            Cells& covered = side[2 * axis + (d > 0 ? 1 : 0)];
            Cells* near = axis < 2 ? &core[2 * axis + (d > 0 ? 1 : 0)] : nullptr;
            const int64_t sign = d > 0 ? 1 : -1;
            const Edge edges[3] = {{x[0], y[0], x[1], y[1]}, {x[1], y[1], x[2], y[2]}, {x[2], y[2], x[0], y[0]}};
            int64_t dx[3], dy[3];
            for (int i = 0; i < 3; ++i) {
                dx[i] = (edges[i].xb - edges[i].xa) * sign;
                dy[i] = (edges[i].yb - edges[i].ya) * sign;
            }
            const int64_t depthMax = kCoreDepth * std::llabs(d);
            Edge climbing[3];   // the edges again, each from its lower end, for the walk up the rows
            for (int i = 0; i < 3; ++i) {
                const Edge& e = edges[i];
                climbing[i] = e.ya <= e.yb ? e : Edge{e.xb, e.yb, e.xa, e.ya};
            }
            const int64_t firstRow = std::max<int64_t>(0, FloorDiv(std::min({y[0], y[1], y[2]}), kCell));
            const int64_t lastRow = std::min<int64_t>(kRows - 1, FloorDiv(std::max({y[0], y[1], y[2]}), kCell));
            for (int64_t r = firstRow; r <= lastRow; ++r) {
                const int64_t low = r * kCell, high = low + kCell;
                int64_t from = 1 << 30, to = -(1 << 30);   // the triangle's span across this row
                for (const Edge& e : climbing) {
                    if (e.yb < low || e.ya > high) continue;
                    if (e.ya == e.yb) {
                        from = std::min(from, std::min(e.xa, e.xb));
                        to = std::max(to, std::max(e.xa, e.xb));
                        continue;
                    }
                    // Where the edge enters this row and where it leaves it.
                    const int64_t run = e.xb - e.xa, rise = e.yb - e.ya;
                    const int64_t in = e.xa + FloorDiv((std::max(low, e.ya) - e.ya) * run, rise);
                    const int64_t out = e.xa + FloorDiv((std::min(high, e.yb) - e.ya) * run, rise);
                    from = std::min(from, std::min(in, out));
                    to = std::max(to, std::max(in, out) + 1);
                }
                const int64_t firstColumn = std::max<int64_t>(0, FloorDiv(from, kCell));
                const int64_t lastColumn = std::min<int64_t>(kColumns - 1, FloorDiv(to, kCell));
                const uint8_t* row = &samples[static_cast<size_t>((axis * kRows + r) * kColumns) * 2];
                for (int64_t c = firstColumn; c <= lastColumn; ++c) {
                    if (++visited > kWorkMax) return false;
                    const int64_t sx = c * kCell + row[c * 2], sy = low + row[c * 2 + 1];
                    const int64_t e0 = dx[0] * (sy - edges[0].ya) - (sx - edges[0].xa) * dy[0];
                    if (e0 < 0) continue;
                    const int64_t e1 = dx[1] * (sy - edges[1].ya) - (sx - edges[1].xa) * dy[1];
                    if (e1 < 0) continue;
                    const int64_t e2 = dx[2] * (sy - edges[2].ya) - (sx - edges[2].xa) * dy[2];
                    if (e2 < 0) continue;
                    const size_t cell = static_cast<size_t>(r * kColumns + c);
                    covered.set(cell);
                    if (near != nullptr && std::llabs(e1 * w[0] + e2 * w[1] + e0 * w[2]) <= depthMax) near->set(cell);
                }
            }
        }
    }
    return true;
}

// The share of the core, 40 cm wide round the axis, that `cells` covers from `bottomCm` to `topCm` up, in thousandths.
int CoreShare(const Cells& cells, int bottomCm, int topCm) {
    int covered = 0;
    for (int c = -10 - kFirstColumn; c < 10 - kFirstColumn; ++c) {
        for (int r = bottomCm / 2 - kFirstHeight; r < topCm / 2 - kFirstHeight; ++r)
            covered += cells.test(static_cast<size_t>(r * kColumns + c)) ? 1 : 0;
    }
    return static_cast<int>(std::llround(covered * 1000.0 / (20 * (topCm - bottomCm) / 2)));
}

}  // namespace

Refusal JudgeBody(const std::vector<Point>& points, const std::vector<Triangle>& triangles,
                  const std::vector<int32_t>& boneDistance, const uint8_t shapeSeed[32], Measures& measures) {
    // Surface and lean, in units: each triangle's area, and the area weighed by its points' mean distance to their bones.
    double area = 0.0, leaning = 0.0;
    for (const Triangle& t : triangles) {
        const Point &a = points[t[0]], &b = points[t[1]], &c = points[t[2]];
        const int64_t ex = b.x - a.x, ey = b.y - a.y, ez = b.z - a.z;
        const int64_t fx = c.x - a.x, fy = c.y - a.y, fz = c.z - a.z;
        const int64_t cx = ey * fz - ez * fy, cy = ez * fx - ex * fz, cz = ex * fy - ey * fx;
        const double w = std::sqrt(static_cast<double>(cx * cx + cy * cy + cz * cz)) / 2;
        area += w;
        leaning += w * static_cast<double>(boneDistance[t[0]] + boneDistance[t[1]] + boneDistance[t[2]]) / 3;
    }
    constexpr double kUnit = kUnitsPerCm;
    measures.surfaceM2 = std::nearbyint(area / kUnit / kUnit / 1e4 * 100) / 100;
    measures.leanCm = static_cast<int>(std::nearbyint(leaning / std::max(area, 1.0) / kUnit));
    if (area > kSurfaceMaxCm2 * kUnit * kUnit) return Refusal::Surface;
    if (leaning > kLeanMaxCm * kUnit * area) return Refusal::Lean;

    const std::vector<uint8_t> samples = DrawSamples(shapeSeed);
    std::vector<Cells> side(6), core(4);
    int visited = 0;
    const bool drawn = Outline(points, triangles, samples, side, core, visited);
    measures.cells = visited;
    if (!drawn) return Refusal::Work;

    size_t most = 0;
    for (const Cells& cells : side) most = std::max(most, cells.count());
    measures.mostM2 = std::nearbyint(static_cast<double>(most) * 4 / 1e4 * 100) / 100;
    int low = 1000, up = 1000;   // the worst upright side's share, in thousandths
    for (const Cells& cells : core) {
        low = std::min(low, CoreShare(cells, 20, 82));
        up = std::min(up, CoreShare(cells, 82, 144));
    }
    measures.lowShare = low / 1000.0;
    measures.upShare = up / 1000.0;
    if (most > kWallCells) return Refusal::Wall;
    if (measures.lowShare < 0.15 || measures.upShare < 0.30 || measures.lowShare + measures.upShare < 0.70)
        return Refusal::NoBody;
    return Refusal::None;
}

}  // namespace coop::skin_file

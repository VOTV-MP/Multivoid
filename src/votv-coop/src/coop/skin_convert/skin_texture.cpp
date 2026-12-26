// coop/skin_convert/skin_texture.cpp -- see skin_texture.h. A picture is an index a pixel into a palette of 256
// colours; in a masked one index 255 is a hole. The ring fill holds one row triple of each ring, so its memory stays
// small however large the picture; the triangle test is in whole numbers over a row's span.

#include "skin_texture.h"

#include <algorithm>
#include <array>
#include <cstdlib>

namespace coop::skin_convert {

namespace {

constexpr uint32_t kRings = 64;
constexpr int64_t kRowsMax = 16000000;   // of masked pictures, over all triangles
constexpr uint8_t kFar = kRings + 1;   // past the last ring

bool Stopped(const std::atomic<bool>* cancel) { return cancel && cancel->load(std::memory_order_relaxed); }

// The Chebyshev distance of every pixel to the nearest solid one, up to kFar.
std::vector<uint8_t> Distances(const Pixels& p) {
    const int w = static_cast<int>(p.width), h = static_cast<int>(p.height);
    std::vector<uint8_t> far(p.hole.size());
    for (size_t i = 0; i < far.size(); ++i) far[i] = p.hole[i] ? kFar : 0;
    const auto near = [&](int x, int y) -> int { return x < 0 || y < 0 || x >= w || y >= h ? kFar : far[y * w + x]; };
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const int best = std::min({near(x - 1, y - 1), near(x, y - 1), near(x + 1, y - 1), near(x - 1, y)});
            if (best + 1 < far[y * w + x]) far[y * w + x] = static_cast<uint8_t>(best + 1);
        }
    }
    for (int y = h - 1; y >= 0; --y) {
        for (int x = w - 1; x >= 0; --x) {
            const int best = std::min({near(x - 1, y + 1), near(x, y + 1), near(x + 1, y + 1), near(x + 1, y)});
            if (best + 1 < far[y * w + x]) far[y * w + x] = static_cast<uint8_t>(best + 1);
        }
    }
    return far;
}

uint8_t Rounded(double v) { return static_cast<uint8_t>(std::min(std::max(v + 0.5, 0.0), 255.0)); }

// Twice the coordinates, so that a texel's centre is a whole number.
struct Doubled {
    int64_t x, y;
};

int64_t FloorDivide(int64_t a, int64_t b) {
    const int64_t q = a / b;
    return (a % b != 0 && (a < 0) != (b < 0)) ? q - 1 : q;
}

// The texels x of one row, with 2 x + 1 = X, where `slope` X + `rest` >= 0, narrowed into low..high.
void Narrow(int64_t slope, int64_t rest, int64_t& low, int64_t& high) {
    // In x: 2 slope x + (slope + rest) >= 0.
    const int64_t a = 2 * slope, b = slope + rest;
    if (a > 0) low = std::max(low, -FloorDivide(b, a));
    else if (a < 0) high = std::min(high, FloorDivide(b, -a));
    else if (b < 0) high = low - 1;
}

// Per row, how many holes lie left of each column.
struct HoleSums {
    uint32_t width = 0;
    std::vector<uint16_t> sums;   // (width + 1) a row
    void Build(const Pixels& p) {
        width = p.width;
        sums.assign(static_cast<size_t>(p.width + 1) * p.height, 0);
        for (uint32_t y = 0; y < p.height; ++y) {
            uint16_t* const row = &sums[static_cast<size_t>(y) * (width + 1)];
            for (uint32_t x = 0; x < width; ++x) row[x + 1] = row[x] + p.hole[static_cast<size_t>(y) * width + x];
        }
    }
    int Holes(int64_t y, int64_t from, int64_t to) const {   // to inclusive
        const uint16_t* const row = &sums[static_cast<size_t>(y) * (width + 1)];
        return row[to + 1] - row[from];
    }
};

// `rows` is what is left of the work bound; false when it ran out.
bool Covered(const Face& face, const Pixels& p, const HoleSums& sums, int64_t& rows, HoleShare& out) {
    const int64_t w = p.width, h = p.height;
    int64_t xs[3], ys[3];
    for (int i = 0; i < 3; ++i) {
        xs[i] = face[i].s;
        ys[i] = face[i].t;
    }
    const auto clamped = [](int64_t v, int64_t low, int64_t high) { return std::min(std::max(v, low), high); };
    const int64_t x0 = clamped(std::min({xs[0], xs[1], xs[2]}), 0, w - 1);
    const int64_t y0 = clamped(std::min({ys[0], ys[1], ys[2]}), 0, h - 1);
    const int64_t x1 = clamped(std::max({xs[0], xs[1], xs[2]}), x0 + 1, w) - 1;
    const int64_t y1 = clamped(std::max({ys[0], ys[1], ys[2]}), y0 + 1, h) - 1;

    const Doubled a{2 * xs[0], 2 * ys[0]}, b{2 * xs[1], 2 * ys[1]}, c{2 * xs[2], 2 * ys[2]};
    const int64_t d = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
    int64_t texels = 0, holes = 0;
    if (d != 0) {
        const int64_t sign = d > 0 ? 1 : -1;
        // n1 = (X - ax)(cy - ay) - (cx - ax)(Y - ay), n2 = (bx - ax)(Y - ay) - (X - ax)(by - ay): inside when both, and
        // d - n1 - n2, have the sign of d.
        const int64_t slope1 = (c.y - a.y) * sign, slope2 = -(b.y - a.y) * sign;
        for (int64_t y = y0; y <= y1; ++y) {
            if (holes > 0 && holes < texels) break;   // some but not all: nothing further changes that
            if (--rows < 0) return false;
            const int64_t Y = 2 * y + 1;
            const int64_t rest1 = (-a.x * (c.y - a.y) - (c.x - a.x) * (Y - a.y)) * sign;
            const int64_t rest2 = ((b.x - a.x) * (Y - a.y) + a.x * (b.y - a.y)) * sign;
            int64_t low = x0, high = x1;
            Narrow(slope1, rest1, low, high);
            Narrow(slope2, rest2, low, high);
            Narrow(-slope1 - slope2, d * sign - rest1 - rest2, low, high);
            if (low > high) continue;
            texels += high - low + 1;
            holes += sums.Holes(y, low, high);
        }
    }
    if (texels == 0) {
        texels = 3;
        for (int i = 0; i < 3; ++i) {
            const int64_t x = clamped(xs[i], 0, w - 1), y = clamped(ys[i], 0, h - 1);
            holes += p.hole[static_cast<size_t>(y * w + x)];
        }
    }
    out = {holes > 0, holes == texels};
    return true;
}

}  // namespace

void DecodeTexture(const Model& model, size_t index, Pixels& out) {
    const Texture& texture = model.textures[index];
    const size_t count = static_cast<size_t>(texture.width) * texture.height;
    out.width = texture.width;
    out.height = texture.height;
    out.rgb.resize(count * 3);
    out.hole.clear();
    // The reader has checked that the indices and the palette lie in the file.
    std::vector<uint8_t> indices(count);
    std::array<uint8_t, 768> palette{};
    model.pictures.Copy(texture.pixels, count, indices.data());
    model.pictures.Copy(texture.pixels + static_cast<int64_t>(count), palette.size(), palette.data());
    bool holed = false;
    for (size_t i = 0; i < count; ++i) {
        for (int k = 0; k < 3; ++k) out.rgb[i * 3 + k] = palette[indices[i] * 3 + k];
        holed |= texture.masked && indices[i] == 255;
    }
    if (holed) {
        out.hole.resize(count);
        for (size_t i = 0; i < count; ++i) out.hole[i] = indices[i] == 255 ? 1 : 0;
    }
}

bool FillHoles(Pixels& p, const std::atomic<bool>* cancel) {
    if (p.hole.empty()) return true;
    const int w = static_cast<int>(p.width), h = static_cast<int>(p.height);
    double sum[3] = {};
    size_t solid = 0;
    for (size_t i = 0; i < p.hole.size(); ++i) {
        if (p.hole[i]) continue;
        for (int k = 0; k < 3; ++k) sum[k] += p.rgb[i * 3 + k];
        ++solid;
    }
    if (solid == 0) {
        std::fill(p.rgb.begin(), p.rgb.end(), uint8_t{0});
        return true;
    }
    double average[3];
    for (int k = 0; k < 3; ++k) average[k] = sum[k] / static_cast<double>(solid);

    const std::vector<uint8_t> far = Distances(p);
    // Per row, a bit for every ring that has a pixel there.
    std::vector<uint64_t> present(h, 0);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const uint8_t d = far[y * w + x];
            if (d >= 1 && d <= kRings) present[y] |= uint64_t{1} << (d - 1);
        }
    }
    // Ring k's values of three rows, by row % 3. A ring k pixel's filled neighbours are all of ring k - 1, so a sweep
    // that computes ring k of row t - k + 1 at step t needs no more.
    std::vector<double> rows(static_cast<size_t>(kRings) * 3 * w * 3);
    const auto rowOf = [&](uint32_t ring, int y) { return &rows[(static_cast<size_t>(ring - 1) * 3 + y % 3) * w * 3]; };
    for (int step = 0; step < h + static_cast<int>(kRings) - 1; ++step) {
        if (Stopped(cancel)) return false;
        for (uint32_t ring = 1; ring <= kRings; ++ring) {
            const int y = step - static_cast<int>(ring) + 1;
            if (y < 0 || y >= h || !(present[y] >> (ring - 1) & 1)) continue;
            double* const out = rowOf(ring, y);
            for (int x = 0; x < w; ++x) {
                if (far[y * w + x] != ring) continue;
                double total[3] = {};
                double count = 0;
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int nx = x + dx, ny = y + dy;
                        if ((!dx && !dy) || nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                        if (far[ny * w + nx] != ring - 1) continue;
                        for (int k = 0; k < 3; ++k) {
                            total[k] += ring == 1 ? p.rgb[(static_cast<size_t>(ny) * w + nx) * 3 + k]
                                                  : rowOf(ring - 1, ny)[nx * 3 + k];
                        }
                        count += 1;
                    }
                }
                for (int k = 0; k < 3; ++k) {
                    out[x * 3 + k] = total[k] / count;
                    p.rgb[(static_cast<size_t>(y) * w + x) * 3 + k] = Rounded(out[x * 3 + k]);
                }
            }
        }
    }
    for (size_t i = 0; i < far.size(); ++i) {
        if (far[i] != kFar) continue;
        for (int k = 0; k < 3; ++k) p.rgb[i * 3 + k] = Rounded(average[k]);
    }
    return true;
}

Refusal JudgeHoles(const Model& model, std::vector<HoleShare>& out, const std::atomic<bool>* cancel) {
    int64_t rows = kRowsMax;
    out.assign(model.faces.size(), {});
    Pixels picture;
    HoleSums sums;
    uint32_t judged = 0;
    for (size_t t = 0; t < model.textures.size(); ++t) {
        if (!model.textures[t].masked) continue;
        bool decoded = false;
        for (size_t f = 0; f < model.faces.size(); ++f) {
            if (model.faces[f][0].texture != t) continue;
            if (!decoded) {
                DecodeTexture(model, t, picture);
                if (picture.hole.empty()) break;
                sums.Build(picture);
                decoded = true;
            }
            if ((judged++ & 63) == 0 && Stopped(cancel)) return Refusal::Cancelled;
            if (!Covered(model.faces[f], picture, sums, rows, out[f])) return Refusal::Work;
        }
    }
    return Refusal::None;
}

}  // namespace coop::skin_convert

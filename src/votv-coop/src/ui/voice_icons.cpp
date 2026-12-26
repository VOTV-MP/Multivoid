// ui/voice_icons.cpp -- see ui/voice_icons.h.

#include "ui/voice_icons.h"

#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/png_codec.h"
#include "ue_wrap/engine/umg_build.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ui::voice_icons {
namespace {

namespace R = ue_wrap::reflection;

constexpr int kSide = 16;
// Texels a cell. The surfaces draw at any size (the DPI scale, the plate size row), mostly between one and two pixels a cell, with
// the engine's smoothing: two texels a cell keep every cell when drawn small and the edges sharp when drawn large.
constexpr int kCell = 2;
constexpr int kTexels = kSide * kCell;

// '#' takes the picture's colour, 'r' is the red stroke; a clear cell beside either is the black edge.
// A microphone and two waves.
constexpr const char* kMicrophone[kSide] = {
    "................",
    "....####........",
    "...######....#..",
    "...######.....#.",
    "...######..#..#.",
    "...######...#.#.",
    ".#.######.#.#.#.",
    ".#.######.#.#.#.",
    ".#..####..#.#.#.",
    ".##......##.#...",
    "..########...#..",
    ".....##......#..",
    ".....##.........",
    "...######.......",
    "................",
    "................",
};

// A walkie-talkie with its aerial, its window and keys, and two waves.
constexpr const char* kWalkieTalkie[kSide] = {
    "...#............",
    "...#............",
    "...#....#...#...",
    "...#.....#...#..",
    "...#######.#.#..",
    "...#######...#..",
    "...##...##..#...",
    "...##...##......",
    "...#######......",
    "...#.#.#.#......",
    "...#######......",
    "...#.#.#.#......",
    "...#######......",
    "...#######......",
    "................",
    "................",
};

// The microphone alone, struck through.
constexpr const char* kMutedMicrophone[kSide] = {
    "................",
    ".rr...####......",
    "..rr.######.....",
    "...rr######.....",
    "....rr#####.....",
    ".....rr####.....",
    "...#.#rr###.#...",
    "...#.##rr##.#...",
    "...#..##rr..#...",
    "...##....rr##...",
    "....######rr....",
    ".......##..rr...",
    ".......##...rr..",
    ".....######..rr.",
    "................",
    "................",
};

struct Rgb {
    uint8_t r, g, b;
};
constexpr Rgb kRed{226, 58, 48};

struct Picture {
    const char*          name;
    const char* const*   map;
    Rgb                  colour;
    ue_wrap::GcPin       pin;   // the texture is ours and nothing but the images that show it references it
    bool                 failed = false;
};

bool Filled(const char* const* map, int x, int y) {
    return x >= 0 && y >= 0 && x < kSide && y < kSide && map[y][x] != '.';
}

bool Edge(const char* const* map, int x, int y) {
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx)
            if (Filled(map, x + dx, y + dy)) return true;
    return false;
}

std::vector<uint8_t> Bgra(const Picture& p) {
    std::vector<uint8_t> px(static_cast<size_t>(kTexels) * kTexels * 4, 0);
    for (int row = 0; row < kTexels; ++row) {
        for (int col = 0; col < kTexels; ++col) {
            const int x = col / kCell, y = row / kCell;
            uint8_t* const at = &px[(static_cast<size_t>(row) * kTexels + col) * 4];
            if (Filled(p.map, x, y)) {
                const Rgb c = p.map[y][x] == 'r' ? kRed : p.colour;
                at[0] = c.b;
                at[1] = c.g;
                at[2] = c.r;
                at[3] = 255;
            } else if (Edge(p.map, x, y)) {
                at[3] = 255;
            }
        }
    }
    return px;
}

}  // namespace

void* Texture(Icon icon) {
    static Picture sPictures[static_cast<int>(Icon::Count)] = {
        {"microphone", kMicrophone, {96, 208, 112}},
        {"walkie-talkie", kWalkieTalkie, {236, 170, 60}},
        {"muted microphone", kMutedMicrophone, {240, 240, 240}},
    };
    Picture& p = sPictures[static_cast<int>(icon)];
    if (p.pin.Held() && R::IsLive(p.pin.Raw())) return p.pin.Raw();
    if (p.failed) return nullptr;
    std::vector<uint8_t> png;
    void* const tex = ue_wrap::png_codec::EncodePng(Bgra(p).data(), kTexels, kTexels, png)
                          ? ue_wrap::umg::CreateTextureFromImageBytes(png.data(), png.size())
                          : nullptr;
    if (!tex || !p.pin.Pin(tex)) {
        p.failed = true;
        UE_LOGW("voice_icons: the %s picture could not be made -- it stays blank", p.name);
        return nullptr;
    }
    return tex;
}

}  // namespace ui::voice_icons

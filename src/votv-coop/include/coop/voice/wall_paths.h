// coop/voice/wall_paths.h -- how much of the world stands between a speaker's head and a listener's: the geometry alone, over any
// trace, so it is judged without a game. coop/voice/voice_walls runs it over the engine's.
//
// The straight line is asked from both heads. Clear, nothing is in the way, whichever way either player faces. Blocked, the two
// hits say how much stands there: one wall or floor when they are close, several or a thick one when they are far apart. Sound also
// goes around, so points beside the obstacle are tried, up to 2.5 m to each side, above and below: a path over one that is clear (a
// doorway, a window, a wall's end, a stairwell, or just the sides of a small thing in the way) costs less the shorter its detour is
// and the more of the sides are open. The answer is the cheaper of through and around.

#pragma once

#include "ue_wrap/core/types.h"

#include <algorithm>
#include <cmath>

namespace coop::voice {

// 0 = open, 1 = one wall, 2 = several or a thick one. `trace(from, to, hit)` answers whether something blocks the line and where it
// is first met from `from`. At most 26 traces: 2 for a clear line.
template <class Trace>
float WallObstruction(const ue_wrap::FVector& ear, const ue_wrap::FVector& mouth, const Trace& trace) {
    using V = ue_wrap::FVector;
    constexpr float kTouchingCm = 30.f;        // two heads this close have no wall between them
    constexpr float kOneWallCm = 80.f;         // hits this close are the two faces of one wall or floor
    constexpr float kManyWallsCm = 500.f;      // and this far apart, a building
    constexpr float kRings[] = {50.f, 120.f, 250.f};
    constexpr float kEdge = 0.12f;             // the least a path around costs: past a corner is not in the open
    constexpr float kBend = 0.75f;             // what the longest detour adds
    constexpr float kLongDetourCm = 250.f;
    constexpr float kOpenSides = 0.6f;         // the share taken off when all four sides are open

    const auto away = [](const V& a, const V& b) {
        return std::sqrt((a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y) + (a.Z - b.Z) * (a.Z - b.Z));
    };
    const float direct = away(ear, mouth);
    if (!(direct > kTouchingCm)) return 0.f;
    V fromEar{}, fromMouth{};
    const bool a = trace(ear, mouth, fromEar);
    const bool b = trace(mouth, ear, fromMouth);
    if (!a && !b) return 0.f;
    if (!a) fromEar = fromMouth;       // a surface that only one side sees
    if (!b) fromMouth = fromEar;

    const float thick = (away(fromEar, fromMouth) - kOneWallCm) / (kManyWallsCm - kOneWallCm);
    const float through = 1.f + std::clamp(thick, 0.f, 1.f);

    // The plane across the line at the obstacle: `side` is level, `over` completes it (up, for a level line).
    const V d{(mouth.X - ear.X) / direct, (mouth.Y - ear.Y) / direct, (mouth.Z - ear.Z) / direct};
    const float level = std::sqrt(d.X * d.X + d.Y * d.Y);
    const V side = level > 0.05f ? V{-d.Y / level, d.X / level, 0.f} : V{1.f, 0.f, 0.f};
    const V over{d.Y * side.Z - d.Z * side.Y, d.Z * side.X - d.X * side.Z, d.X * side.Y - d.Y * side.X};
    const V mid{(fromEar.X + fromMouth.X) * 0.5f, (fromEar.Y + fromMouth.Y) * 0.5f, (fromEar.Z + fromMouth.Z) * 0.5f};
    for (const float r : kRings) {
        int open = 0;
        float detour = 0.f;
        for (int i = 0; i < 4; ++i) {
            const V& axis = i < 2 ? side : over;
            const float s = i % 2 == 0 ? r : -r;
            const V via{mid.X + axis.X * s, mid.Y + axis.Y * s, mid.Z + axis.Z * s};
            V unused{};
            if (trace(ear, via, unused) || trace(mouth, via, unused)) continue;
            const float extra = away(ear, via) + away(via, mouth) - direct;
            detour = open == 0 ? extra : (std::min)(detour, extra);
            ++open;
        }
        if (open == 0) continue;
        const float bend = kEdge + kBend * std::sqrt(std::clamp(detour / kLongDetourCm, 0.f, 1.f));
        return (std::min)(through, bend * (1.f - kOpenSides * static_cast<float>(open - 1) / 3.f));
    }
    return through;
}

}  // namespace coop::voice

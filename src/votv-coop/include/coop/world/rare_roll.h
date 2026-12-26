// coop/world/rare_roll.h -- one rare happening's own clock, in the shape of the game's: a roll every so many minutes of the game's
// day, each won by a small chance, whatever the other happenings do. The host's alone. Pure.

#pragma once

#include <cstdint>

namespace coop::rare_roll {

// xorshift: the next number of `state`, which is never 0.
inline uint32_t Next(uint32_t& state) {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}
inline float Unit(uint32_t& state) { return static_cast<float>(Next(state) >> 8) / 16777216.f; }

struct Clock {
    int   minMinutes = 100, maxMinutes = 200;   // of the game's day, between two rolls; the game's own are 5 to 10 real minutes
    float chance = 0.f;                         // of the first roll
    float rise = 0.f;                           // what each lost one adds, until one is won
    int   lost = 0;
    int64_t next = -1;                          // the minute of the next roll; -1 before the first look at the time

    // Whether this happening comes up at `now`, the game's minutes since its first day. A roll the time jumped over by more than an
    // hour (a night slept through) is lost, as is one while nobody looked.
    bool Due(int64_t now, uint32_t& rng) {
        const bool first = next < 0 || next - now > maxMinutes;   // a world's first look, or its time went back
        if (!first && now < next) return false;
        const bool late = !first && now - next > 60;
        next = now + minMinutes + static_cast<int64_t>(Unit(rng) * static_cast<float>(maxMinutes - minMinutes));
        if (first || late) return false;
        if (Unit(rng) >= chance + rise * static_cast<float>(lost)) {
            ++lost;
            return false;
        }
        lost = 0;
        return true;
    }
};

bool RunRareRollSelftest();

}  // namespace coop::rare_roll

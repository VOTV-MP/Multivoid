// coop/player/far_double_watch.h -- when the double (coop/player/far_double) goes: never while it is looked at, but for a look held
// on it too long. And how often one comes. Pure.

#pragma once

#include "coop/world/rare_roll.h"

#include <cstdint>

namespace coop::far_double {

struct Watch {
    enum class Verdict : uint8_t { Stays, Goes, NeverSeen };

    float holdS = 6.5f;     // the look held on it that makes it go, 5 to 8 s
    float seenS = 0.f;      // in view near the middle, in all
    float heldS = 0.f;      // looked straight at without a break
    float inViewS = 0.f;    // in view without a break
    float hiddenS = 0.f;    // out of view without a break
    float ageS = 0.f;

    // `visible`: in the picture with nothing before it. `offDeg`: how far from the middle of the view.
    Verdict Step(float dt, bool visible, float offDeg);
    bool Seen() const { return seenS >= 0.4f; }
};

// The host's clock for it, in the hours of the day it may stand in.
inline constexpr int kFirstHour = 6, kLastHour = 19, kFirstDay = 1;
inline bool HourFits(int hour, int day) { return hour >= kFirstHour && hour < kLastHour && day >= kFirstDay; }
inline coop::rare_roll::Clock NewClock() { return {100, 200, 0.02f, 0.003f}; }

bool RunFarDoubleSelftest();

}  // namespace coop::far_double

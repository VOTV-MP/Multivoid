// coop/interactables/washer_reach.h -- how far from its holder a pressure washer cleans, for every judge of its asks.
//
// The washer (prop_waterShooter_C) throws its drops from its holder's camera at 5000 uu/s with a random 100 more
// (prop_waterShooter dump: GetForwardVector * 5000, RandomUnitVector * 100), each drop living 10 s under gravity 980. The
// farthest a drop lands on level ground is v * v / g = 5100 * 5100 / 980 = 26540 uu, well inside that life. A judge adds
// its own allowances (the target's size, the sender's pose age) on top.

#pragma once

namespace coop::washer_reach {

inline constexpr float kDropReachCm = 26540.f;

}  // namespace coop::washer_reach

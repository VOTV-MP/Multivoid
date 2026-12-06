// coop/dev/bury_drill_use_detail.h -- what the two halves of the bury use arms share (src tree, not include/): the marks the client and the
// host leave each other, and the reading of a distance. Private to coop/dev/bury_drill_use.cpp (the client) and
// coop/dev/bury_drill_use_host.cpp (the host); see coop/dev/bury_drill_use.h.

#pragma once

#include "ue_wrap/core/types.h"

#include <cmath>

namespace coop::dev::bury_drill_use::detail {

inline constexpr const char* kStandMark = "bury_use_stand";           // the client's: the mound it stands at and its own place, six numbers
inline constexpr const char* kThrownMark = "bury_fill_thrown";        // the client's: the ball has left its hand
inline constexpr const char* kPileRefusedMark = "bury_pile_refused";   // the host's: its red denied the client's throw of the carried clump
inline constexpr const char* kHostRestMark = "bury_fill_host_rest";   // the host's: its copy of the ball rests beside the standing hole
inline constexpr const char* kItemMark = "bury_use_item";             // the host's: the element id of the item it spawned for the client to take
inline constexpr float kRestCmPerS = 5.f;                             // a ball slower than this is at rest: its physics has settled

inline float Dist(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// HOST: the host half's state starts over (the session ended).
void ResetHost();

}  // namespace coop::dev::bury_drill_use::detail

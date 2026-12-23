// coop/dev/ping_drill_detail.h -- what the ping drill's files share (a private header: src tree, not include/). Game thread.

#pragma once

#include "coop/session/rig_verdict.h"

#include <cstdint>

namespace coop::dev::ping_drill {

namespace detail {
// The sender's own 5 s between pings, and a margin: the next ping is asked no sooner.
inline constexpr uint64_t kBetweenPingsMs = 5200;
// The frames the camera takes to follow a control rotation before a view ray is cast.
inline constexpr int kAimTicks = 10;

// When this peer last asked for a ping, by the drill or by a posted key; 0: never.
extern uint64_t g_lastAskMs;

// The verdict, said once; whatever the drill raised is put down and the rows it changed are written back.
void Finish(coop::rig_verdict::Outcome o, const char* fmt, ...);

// This peer's camera looks down at the ground ahead, turned `yawOffset` degrees from where it first looked. False when
// there is no controller to turn.
bool AimDown(float yawOffset);
}  // namespace detail

// The client's key arms (ping_key_drill.cpp).
namespace key {
// One step; true once every arm has held.
bool Tick();
// Puts down what an arm raised and writes the rows back. Safe to call at any time.
void Restore();
}  // namespace key

}  // namespace coop::dev::ping_drill

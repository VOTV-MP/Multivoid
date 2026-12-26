// coop/dev/dead_body_drill.h -- [dev] a player who dies lies on every other screen and stands again once it wakes.
// Row dead_body_drill = off|green|red|life_red|late, the same value on every peer. Slot 1 dies by the game's own `kill`,
// which leaves its health; the host says the one verdict once every viewer (the host and each other client) has answered.
// A viewer reads slot 1 as it is shown here: dead, its fall displayed with the head low; alive again, standing.
//   green     first slot 1 only lies down, shown so and read alive, and gets up; then it dies
//   red       the dying peer's ragdoll bit leaves a death out: FAIL at the revive, the body stood
//   life_red  the dying peer's pose keeps its health: FAIL, read alive while dead
//   late      two guests; slot 2 leaves and joins again while slot 1 dies (the rig's rejoin on "slot 2 may go"), and
//             slot 1's revive is held until slot 2 has read the body
// "rig: VERDICT dead-body PASS|FAIL|INVALID"; any viewer's FAIL is said at once. Every verdict is decided by an event; a
// bound of 90 s on a wait only says INVALID. dead_body_viewers says how many players other than slot 1 the run has.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::dead_body_drill {

// Game thread, once per pump tick; a single latched read when off.
void Tick(coop::net::Session* session);

// Back to the first step.
void OnDisconnect();

// [dev red] True when the ragdoll bit of a dead player's pose is to be left out. False unless dead_body_drill=red.
bool BitLeavesOutTheDead(bool dead);

// [dev red] True when a dead player's pose is to keep its health. False unless dead_body_drill=life_red.
bool PoseKeepsTheHealth();

// [dev] True while the late arm holds this player's revive back. Any thread; false once the drill ends.
bool HoldsRevive();

}  // namespace coop::dev::dead_body_drill

// coop/dev/chamber_drill.h -- [dev] the teleport chamber's event makes one chamber, the host's (coop/world/event_box_authority).
// chamber_drill=run on the host and slot 1: each runs its own trigger_tpChamberSpawn_C, as its own copy of the event box
// does at a walk-in; 43 s on the game makes the chamber and shows the flash. The host says `rig: VERDICT chamber
// PASS|FAIL|INVALID`: PASS when slot 1's trigger ran its show and slot 1 holds the host's one chamber and one gravity gun.
// Slot 1 counts them behind the drill marks the host sends after their spawns. A bound only says INVALID.
// Red: chamber_refuse_off. Dev layer.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::chamber_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::chamber_drill

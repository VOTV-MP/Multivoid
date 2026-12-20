// coop/dev/prank_drill.h -- the eventer's salt pile, oil stains and jumping alien reach every player (coop/world/prank_sync,
// coop/creatures/npc_world_enum's eventer and oil catch, coop/world/spawn_authority's alien rows). prank_drill=<arm> on
// every peer; the host fires the event through the eventer (coop/dev/event_trigger) and says `rig: VERDICT prank
// PASS|FAIL|INVALID`, a bound only INVALID.
//   alien: the host's alien shows by its own box; slot 1's copy must show, and its own begin play must have been
//          refused (reds prank_alien_off on both, prank_alien_row_off on both).
//   join:  the host's alien shows before slot 2 joins; slot 2's copy must show (red prank_join_off on the host).
//   salt, oil: slot 1 must hold a copy of the host's salt pile, or of its oil stains (red prank_catch_off on the host).
// Dev layer.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::prank_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::prank_drill

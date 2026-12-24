// coop/dev/wisp_zap_drill.h -- the Thunder Wisp's zap is seen by every player (coop/creatures/wisp_zap_sync).
// wisp_zap_drill=run on BOTH peers: the host spawns four zaps (hoelUfoAttack_C, the actor a Wisp's attackBeam spawns) 60 m
// over slot 1, 2 s apart, each struck at a marker 30 m over it, clear of any roof; slot 1 counts the beams its shown zaps
// drew. The host says `rig: VERDICT wispzap PASS|FAIL|INVALID`: PASS when slot 1 drew a beam for every zap the host sent; a
// bound only says INVALID. Red: wisp_zap_off. Dev layer.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::wisp_zap_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::wisp_zap_drill

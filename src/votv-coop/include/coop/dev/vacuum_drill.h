// coop/dev/vacuum_drill.h -- [dev] a client's vacuum takes what it pulls in (coop/props/prop_act_host's fit).
// vacuum_drill=run on the host and slot 1: the host puts a screwdriver before slot 1's body; slot 1 takes the vacuum in its
// hand and holds its right use aimed at it. The pull makes slot 1 the prop's syncer, so the host's copy is parked, and at the
// eye the vacuum asks the host for the prop. The host says `rig: VERDICT vacuum PASS|FAIL|INVALID`: PASS when the prop is gone
// on both, FAIL when it came to the eye and still stands on the host. A bound only says INVALID. Red: prop_act_parked_off. Dev layer.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::vacuum_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::vacuum_drill

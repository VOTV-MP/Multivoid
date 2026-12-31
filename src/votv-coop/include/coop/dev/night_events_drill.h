// coop/dev/night_events_drill.h -- the red door and the gray boars are the host's (coop/world/wanderer_sync,
// coop/world/spawn_authority). night_events_drill=run on BOTH peers. The host opens the red door at a new place and stands a
// gray boar far from slot 1. Slot 1 reads its own world to the host, which compares: as many boars on both, the copy's own
// mind refused there, the door at the same place and open. The host says `rig: VERDICT night PASS|FAIL|INVALID`; a bound
// only says INVALID. Red arm: event_cue_send_off on slot 1. Dev layer.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::night_events_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::night_events_drill

// coop/dev/boar_war_drill.h -- the fossil boar war's rumble plays for every player (coop/world/boar_war_sync).
// boar_war_drill=run on BOTH peers: the host spawns event_fossilBoarWar_C 20 m from its player and waits 8 s, past the
// event's one-second delay; slot 1 counts the host's rumbles it played. The host says `rig: VERDICT boarwar
// PASS|FAIL|INVALID`: PASS when slot 1 played one; a bound only says INVALID. Red: boar_war_rumble_off. Dev layer.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::boar_war_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::boar_war_drill

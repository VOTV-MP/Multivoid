// coop/dev/falling_body_drill.h -- the body saucer's falling body reaches every player (coop/creatures/npc_world_enum's
// ufoDropper_body_C catch source). falling_body_drill=run on BOTH peers: the host runs the fallbody event through the
// eventer; once the saucer's falling body stands on the host, slot 1 must hold a copy of it. The host says `rig: VERDICT
// fallbody PASS|FAIL|INVALID`; a bound only INVALID. Red falling_body_off on the host: the saucer's row is left out of the
// catch, so the body falls on the host alone (FAIL). Dev layer.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::falling_body_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::falling_body_drill

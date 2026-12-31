// coop/dev/falling_body_drill.h -- [dev] the body saucer's falling body reaches a guest (fallingBody_C, a listed world
// actor: coop/world/world_actor_sync). falling_body_drill=run on BOTH peers: the host runs the fallbody event and has the
// saucer deploy; slot 1 must hold one copy of the body, which falls and is gone once the host says its own ended. The
// host says `rig: VERDICT fallbody PASS|FAIL|INVALID`; a bound only INVALID. Red falling_body_off on the host: the body
// is off the list and falls on the host alone (FAIL).
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::falling_body_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::falling_body_drill

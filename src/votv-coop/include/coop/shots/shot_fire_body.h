// coop/shots/shot_fire_body.h -- a gun's fire body, watched on both roles. Each body the local player's gun runs is a
// numbered shot: its row, a shot number, the origin and direction the gun reads for itself, and the shot actors born
// while it ran (coop/shots/shot_registry.h). This stage only numbers and logs; nothing is sent and nothing is claimed.
//   - The body is found at the script gate (prop_funGun_C::fireBulletPrimary, which the pistol, the shotgun and the
//     minigun inherit, and the crossbow's own override). Its PRE records the body's function and the gun and opens the
//     shot; its POST closes it. "Is my body running" is asked of the gate's own scope, never of a counter.
//   - A body whose PRE found no POST (a cancel elsewhere, a fault the firewall absorbed) is closed on the next tick.
//   - A deferred spawn of a shot actor class while a body runs is the shot's actor (OnBirth, fed by the explosion
//     lane's spawn seam, whose hook is the one place every Blueprint deferred spawn passes).
// Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::shots {

// Store the session and register the body watches; idempotent, called every load tick. A watch the gate refuses is
// retried once a second, at most 30 times, then said once.
void Install(coop::net::Session* s);

// Close the bodies that began and never ended, and the receive boundary's refusal window (coop/shots/shot_wire.h). Game
// thread, every tick.
void Tick();

// Every Blueprint deferred spawn: `sourceObject` is the spawning Blueprint, `born` the unfinished actor. A shot actor
// class born inside a running body is recorded under that body's shot.
void OnBirth(void* sourceObject, void* born);

// A new world: the held shot actors and the open bodies belong to the world that ended.
void OnWorldChange();

// Say what the session saw, then forget it all, the shot numbering included.
void OnDisconnect();

}  // namespace coop::shots

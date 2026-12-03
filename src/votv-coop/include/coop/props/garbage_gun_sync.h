// coop/props/garbage_gun_sync.h -- a garbage gun's shot, made by the host.
// Gameplay/network layer (principle 7); the engine is reached through ue_wrap.
//
// The garbage gun's left use spawns a garbage clump at its holder's camera and throws it along the
// camera's forward. A clump carries no key, so a client's clump never reached the host: it lay on the
// shooter's machine alone. Here a client's own clump is removed the moment its use returns and its
// place and speed go to the host (GarbageShot), which makes the clump; the host's birth crosses to
// every peer as any clump's does. The host's own shot is the game's. Late join: nothing to replay,
// since a clump the host made is in its world.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct GarbageShotPayload;
}  // namespace coop::net

namespace coop::garbage_gun_sync {

// Watch the gun's left use and cache the session. Idempotent. Game thread.
void Install(coop::net::Session* session);

// HOST: a client's shot. The sender's body must stand within 6 m of the clump's start; a sender's
// shots are at least 150 ms apart. Game thread.
void OnGarbageShot(int senderSlot, const coop::net::GarbageShotPayload& p);

}  // namespace coop::garbage_gun_sync

// coop/props/gun_sync.h -- a fun gun's shot is seen and heard by every player.
//
// A fun gun (prop_funGun_C and the many guns that are its data-only children) fires through fireBulletPrimary: one or
// more line traces from the holder's view, each hit's damage and push, its material's impact sound and particles, a
// bullet hole, and the gun's own fire sound and muzzle flash. All of it ran on the shooter's machine alone. The damage
// a client's shot deals a creature goes to the host as the hit lane's intent (coop/player/hit_intent), whose judge
// knows a gun's reach and damage (coop/player/hit_judge). The rest is this lane's:
//   SHOOTER -- after each of its own hitscan shots, sends its eye, aim, pellets and spread (GunShot); a client's to
//              the host, which passes it on.
//   OTHERS  -- play the gun's fire sound and muzzle flash on their copy of the shooter's hand item, and trace each pellet
//              from the shooter's eye to leave the bullet hole and the material's impact sound and particles where it
//              lands.
// Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct GunShotPayload;
}  // namespace coop::net

namespace coop::gun_sync {

void Install(coop::net::Session* session);
void Tick();

void OnShot(int senderSlot, const coop::net::GunShotPayload& p);

void OnDisconnect();

}  // namespace coop::gun_sync

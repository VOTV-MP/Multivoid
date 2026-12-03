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
struct GunShotAskPayload;
class Session;
struct GunShotPayload;
}  // namespace coop::net

namespace coop::gun_sync {

void Install(coop::net::Session* session);
void Tick();

void OnShot(int senderSlot, const coop::net::GunShotPayload& p);

void OnDisconnect();

// A kavotia or Igetis gun fires a shot actor (kavotiaShot_C, tentacleBallShot_C), a world actor the host mirrors; a
// client's own was its alone. CLIENT: the shot its own gun's fire made is removed and asked of the host (GunShotAsk). A
// doohickey's laser (doohickeyLazer_C) shoots in its own begin play, so its fire is refused before it is made and asked
// from the player's eyes; the host's laser is mirrored to every peer, the shooter included. A star spawner's ceiling stars
// (ceilingstars_C) go as a kavotia's shot does.
// HOST: a client's shot, fired within 6 m of the sender's body, five a second at most, mirrored to every peer. Game thread.
void OnGunShotAsk(int senderSlot, const coop::net::GunShotAskPayload& p);

}  // namespace coop::gun_sync

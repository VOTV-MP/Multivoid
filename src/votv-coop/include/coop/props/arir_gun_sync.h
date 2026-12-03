// coop/props/arir_gun_sync.h -- an arir gun's beam and its opening are every player's, its hits the host's. Game thread.
// An arir gun (prop_arirGun_C) opens and closes with a montage and fires an arirGun_shoot_C beam, whose begin play
// traces, damages and pushes what it hits; all of it ran on the holder's machine alone. Here:
//   SHOOTER -- its own shot (as the shot begins) and its gun's open or close go out (ArirGun); a client's to the host,
//              which passes them on.
//   HOST    -- fires its copy of a client's gun, so the beam whose hits count is the host's.
//   OTHERS  -- fire, open or close their copy of the shooter's hand item; a client's copy of another's gun never fires
//              a beam of its own (a hard hit's fireBeam), and its beam's damage is refused as a client's always is.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct ArirGunPayload;
}  // namespace coop::net

namespace coop::arir_gun_sync {

void Install(coop::net::Session* session);
void Tick();

void OnState(int senderSlot, const coop::net::ArirGunPayload& p);

void OnDisconnect();

}  // namespace coop::arir_gun_sync

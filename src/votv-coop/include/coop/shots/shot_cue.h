// coop/shots/shot_cue.h -- the host's cue of a shot: a ShotCue to every client whose puppet is within 40000 cm of the
// shot's origin, the shooter excluded, and the host's own show when its own player is in range too. It is sent for a shot
// the host judged (a client's report, from shot_judge) and for the host's own fire body at its POST (from shot_fire_body),
// which no judge sees. The recipients are kept in the shot's ring entry (shot_ring.h) so the shot's SPENT, the cue that
// says its blast happened and its show copy ends, goes to the same peers, once.
//   - A client's rocket: SPENT is sent when the blast judge decides its blast ask, accepted or refused
//     (explosion_request_host).
//   - The host's own rocket: SPENT is sent from the explosion birth seam (explosion_sync), by the shot number the rocket was
//     recorded under as the explosion's source; where that source does not resolve, the rocket's registry entry going dead
//     is the event. Both find the same one-shot recipients, so the second is nothing. The host's own sticky bomb is
//     followed the same way (it has no copy to end): its blast, or its death, spends its entry in slot 0's ring.
// MTA relays a bullet packet it accepted to the shooter's near list, not to everyone (CGame.cpp Packet_Bulletsync, :2577
// RelayNearbyPacket); the near list here is the 40000 cm of the shot's origin. Game thread.

#pragma once

#include "coop/player/slot_mask.h"

#include <cstdint>

namespace coop::net {
class Session;
struct RpgRocketPose;
}  // namespace coop::net

namespace coop::shots {
struct Row;
}  // namespace coop::shots

namespace coop::shots::cue {

// Store the session; called every load tick.
void Install(coop::net::Session* s);

// HOST: the shooter's shot `seq` of `row` was judged: cue it. `alt` is set when the shot's projectile is the row's second
// class (the zeus bolt), which only the host's own body knows: a client's report names no class. Returns who got it (bit 0:
// the host played it itself); empty when the cue is off, nobody was in range, or this is not a host.
coop::players::SlotMask SendJudged(uint8_t shooter, const Row& row, uint16_t seq, bool alt, const float origin[3],
                                   const float dir[3], const float end[3]);

// HOST: the host's own fire body of `row` ended with shot `seq`: cue it and keep who got it. `alt` as for SendJudged.
void SendOwn(const Row& row, uint16_t seq, bool alt, const float origin[3], const float dir[3], const float end[3]);

// HOST: the effect of the shooter's judged shot `seq` of the effect row `row` was made on the prop `targetEid`: its look goes to the
// clients whose puppet is within the cue's range of the shot's `origin` (the same near list as a cue) and to the shooter, whose
// own add was refused. Nothing when the cue is off or this is not a host. Counted in the lane's effectLookSent.
void SendEffect(uint8_t shooter, const Row& row, uint16_t seq, uint32_t targetEid, const float origin[3]);

// HOST: shot `seq` of `slot` blasted: SPENT to the peers its cue reached, once; nothing for a shot with no cue or no show
// copy to end.
void SendSpent(uint8_t slot, uint16_t seq);

bool SendRpgReplay(uint8_t shooter, int viewer, uint32_t sample, const coop::net::RpgRocketPose& rocket,
                   const float dir[3]);

// Whether the host has a shot of its own to watch for a blast: a sticky bomb or launcher rocket cued and not yet spent, or
// an RPG rocket the shot registry still watches. The one test an explosion's birth pays for the host's own blasts, so a
// host with none pays nothing.
bool WatchingOwnBlasts();

// HOST: an explosion was born from `sourceObject`: when it is a rocket the host's own body recorded, its SPENT. The first
// one of a session says whether the source resolved.
void OnOwnBlast(void* sourceObject);

// HOST: the registry-destroy fallback of the host's own rockets. Cheap when none is open; every tick.
void Tick();

void OnWorldChange();
void OnDisconnect();

}  // namespace coop::shots::cue

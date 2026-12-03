// coop/props/detector_sync.h -- a metal detector's beep and pulse, seen and heard by every player.
//
// A metal detector (comp_metalDetector_C, on the held prop_mdetect_C and on a mainPlayer_C wearing the equipment) runs
// checkRadius every 0.25 s while on: it traces 5 m along its direction (the holder's camera), finds the closest buried
// item within 25 m of the hit, sets its strength (`powr`) and beep interval (`maxt`, 1 s down to 0.05 s, 2 s with
// nothing found), shows a pulse (eff_metaldetectorpulse) at the hit and beeps (`detectbeep`, pitch 1 to 1.5, 0.8 with
// nothing) from its own audio component. All of it ran on the holder's machine alone. Now:
//   HOLDER -- after each of its own detector's checks, sends the hit, its normal, the strength and whether anything was
//             found (DetectorPulse): a client to the host, which plays it and passes it to the other clients.
//   OTHERS -- show the pulse at the hit, and beep at the holder's body at the game's own interval and pitch while the
//             holder's checks keep coming. The detector's own glow stays its holder's. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct DetectorPulsePayload;
}  // namespace coop::net

namespace coop::detector_sync {

void Install(coop::net::Session* session);
void Tick();

void OnPulse(int senderSlot, const coop::net::DetectorPulsePayload& p);

void OnDisconnect();

}  // namespace coop::detector_sync

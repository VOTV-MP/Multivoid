// coop/props/detector_sync.h -- a metal detector's beep and pulse, seen and heard by every player.
//
// A metal detector (comp_metalDetector_C, on the held prop_mdetect_C and on a mainPlayer_C wearing the equipment) runs
// checkRadius every 0.25 s while on (ue_wrap/devices/metal_detector.h says what it computes). All of it ran on the holder's
// machine alone. Now:
//   HOLDER -- after each of its own detector's checks, sends what the game wrote (DetectorPulse): with an item found, the
//             hit, its normal and the strength; with none, an empty check. A client sends to the host, which judges it
//             (a budget of checks, the hit within reach of the sender's body) and passes it to the other clients.
//   OTHERS -- show the pulse at the hit when an item was found, and beep at the holder's body on the game's own interval
//             and pitch while the holder's checks keep coming. The detector's own glow stays its holder's. Game thread.
// Not replayed to a joiner: a check is a transient act, and the holder's next one reaches the joiner once it is world ready.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct DetectorPulsePayload;
}  // namespace coop::net

namespace ue_wrap::metal_detector {
struct Check;
}

namespace coop::detector_sync {

// The wire form of one check the game wrote: the one encoding of the lane, used for this peer's own detector's check and by
// the detector drill for the check it makes. An empty check is all zero; a found one carries the hit, its normal (each
// axis times 127) and the strength.
void EncodeCheck(const ue_wrap::metal_detector::Check& check, coop::net::DetectorPulsePayload& out);

void Install(coop::net::Session* session);
void Tick();

// `senderSlot`: the slot the message came from (0 the host's). The payload is well formed (the dispatcher checked it).
void OnPulse(int senderSlot, const coop::net::DetectorPulsePayload& p);

// A peer left the session: its check budget and what this peer last heard of its detector go, so the slot's next occupant
// starts clean.
void OnPeerLeft(uint8_t slot);

void OnDisconnect();

// This session's counts, for the detector drill's verdict and the session-end line.
struct Counts {
    uint32_t checks = 0;          // this peer's own detector's checks seen by the watch
    uint32_t sent = 0;            // ... of them sent
    uint32_t applied = 0;         // other players' checks played here (the host: a client's that passed its bound)
    uint32_t shown = 0;           // ... whose pulse effect was spawned
    uint32_t beeps = 0;           // beeps played at another player's body
    uint32_t noBody = 0;          // beeps due where that player's body is not here
    uint32_t refusedReach = 0;    // HOST: a check whose hit was not within reach of the sender's body
    uint32_t refusedRate = 0;     // HOST: a check over the sender's budget
    uint32_t asked = 0;           // CLIENT: this player's checks asked of the host
    uint32_t answered = 0;        // HOST: a client's asks run here as the game's check
    uint32_t noDetector = 0;      // HOST: a client's asks with no detector of its here to run them on
    uint32_t ownApplied = 0;      // CLIENT: the host's answers written into this player's detector
};
Counts Stats();

}  // namespace coop::detector_sync

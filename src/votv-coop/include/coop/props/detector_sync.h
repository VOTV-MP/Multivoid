// coop/props/detector_sync.h -- a metal detector's check, the host's, and its beep and pulse, seen and heard by every player.
//
// A metal detector (comp_metalDetector_C, on the held prop_mdetect_C and on a mainPlayer_C wearing the equipment) runs
// checkRadius every 0.25 s while on (ue_wrap/devices/metal_detector.h says what it computes). It finds the closest buried
// item, and the buried items are the host's. Now:
//   HOST   -- after each of its own detector's checks, sends what the game wrote (DetectorPulse): with an item found, the
//             hit, its normal and the strength; with none, an empty check. A client's ask is judged (world ready, alive, a
//             budget of checks, the trace within reach of the sender's body, a detector of its here) and run as the game's
//             check on the host's copy of that detector; the result goes to the asker and to the other clients.
//   CLIENT -- every checkRadius is cancelled; its own detector's is sent as an ask with the aim, and the host's answer is
//             written into that detector as the check writes it. A refused ask is answered with an empty check.
//   OTHERS -- show the pulse at the hit when an item was found, and beep at the holder's body on the game's own interval
//             and pitch while the holder's checks keep coming. Game thread.
// Not replayed to a joiner: a check is a transient act, and the holder's next one reaches the joiner once it is world ready.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct DetectorPulsePayload;
}  // namespace coop::net

namespace ue_wrap {
struct FVector;
}
namespace ue_wrap::metal_detector {
struct Check;
}

namespace coop::detector_sync {

// The wire form of one check the game wrote: the one encoding of the lane, used for this peer's own detector's check and by
// the detector drill for the check it makes. An empty check is all zero; a found one carries the hit, its normal (each
// axis times 127) and the strength.
void EncodeCheck(const ue_wrap::metal_detector::Check& check, coop::net::DetectorPulsePayload& out);

// The wire form of a client's ask: the detector's aim point and its aim (a unit vector, each axis times 127), flags
// kDetectorAsk and kDetectorWorn for a worn detector. False, `out` zeroed, when a field is not finite or the aim has no length.
bool EncodeAsk(const ue_wrap::FVector& at, const ue_wrap::FVector& dir, bool worn, coop::net::DetectorPulsePayload& out);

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
    uint32_t cancelled = 0;       // CLIENT: checks cancelled at the gate, every detector's
    uint32_t asked = 0;           // CLIENT: this player's checks asked of the host
    uint32_t ownApplied = 0;      // CLIENT: the host's answers written into this player's detector
    uint32_t ownFound = 0;        // ... of them found
    uint32_t answered = 0;        // HOST: a client's asks run here as the game's check
    uint32_t answeredFound = 0;   // ... of them found
    uint32_t refusedNotReady = 0; // HOST: a message from a slot that is not world ready
    uint32_t refusedDead = 0;     // HOST: ... whose player is not alive
    uint32_t refusedRate = 0;     // HOST: ... over the sender's budget
    uint32_t refusedNotAsk = 0;   // HOST: a client's own check, never taken
    uint32_t refusedNoBody = 0;   // HOST: an ask whose sender has no body here yet
    uint32_t refusedReach = 0;    // HOST: an ask whose trace is not within reach of the sender's body
    uint32_t refusedNoDetector = 0;  // HOST: an ask with no detector of the sender's here to run it on
    uint32_t refusalsAnswered = 0;   // HOST: refusals answered to the asker with an empty check
};
Counts Stats();

}  // namespace coop::detector_sync

// coop/interactables/drone_call_intent.h -- the garage console's call/send button and the drone menu's "take the sack
// off", as a client's intent the host presses. Overview: docs/devices.md. Gameplay/network layer (principle 7).
//
// The console's keyboard runs drone.triggerFly(console) and its other face toggles leaveAfter5min and clicks. The
// console holds its drone as a LEVEL reference, so a client's press reached its own mirror, whose flight tick drone_sync
// suppresses, and told nobody. So the client's body is refused at the script-body gate and the press is sent. The console
// is not named (level-baked, no save key or element id): the host resolves the one the sender stands at, which IS the
// reach test, re-tests the lid, then calls/sends or flips leaveAfter5min (DroneState carries it) and clicks; the
// presser's machine clicks for the body it cancelled. Nothing to replay on a late join.
//
// The drone's menu is the drone's own: a client's action 7 on a parked drone that holds a sack is sent as
// drone_verb::kDropSack, and the host judges the sender's reach to the drone and runs its dropSack; the sack it spawns
// crosses as a prop. The gate is on actionOptionIndex, not on dropSack, which the drone's load calls.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct DroneFlyIntentPayload;
}  // namespace coop::net

namespace coop::drone_call_intent {

// Watch the console's action verb (client) and cache the session. Idempotent; retried while the
// gate refuses. Game thread.
void Install(coop::net::Session* session);

// Per pump tick: keep the gate enabled for this session and run one queued press per peer per
// token (host). Game thread.
void Tick(coop::net::Session& session);

// HOST: a client asks for a press. Queued here and performed from Tick under the rate limit.
void OnDroneFlyIntent(coop::net::Session& session, const coop::net::DroneFlyIntentPayload& payload,
                      uint8_t senderSlot);

// Session teardown: the counters are dropped. A sender's queue, its bucket and its said-once latch live in its
// per-slot state and go with its occupant, so the next occupant of the slot starts clean.
void OnDisconnect();

// The presses (either face, or the sack's) this client has sent the host (the drills' proof that a press
// reached the lane's gate). Game thread.
uint64_t SentCount();

}  // namespace coop::drone_call_intent

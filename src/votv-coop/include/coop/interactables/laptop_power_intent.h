// coop/interactables/laptop_power_intent.h -- a client's own press of the base computer's power button is a request,
// which the host's computer answers.
//
// On a client the press (laptop_C::actionOptionIndex, the power action) is refused at the script gate and sent as the
// value that client wants, the opposite of its own settled isOpened. The host presses its own computer for it, from a
// bounded queue at a bounded rate, once nobody else holds the computer and the sender is within reach; a request it
// serves and does not run it answers with its level, to that client alone. The level itself crosses in
// coop/interactables/laptop_power, which a client's computer then follows. The shape is the camera's
// (coop/interactables/camera_toggle_intent). MTA precedent: SetVehicleEngineState, a server-held state
// (reference/mtasa-blue/Server/mods/deathmatch/logic/CStaticFunctionDefinitions.cpp:7260). Game thread throughout.

#pragma once

#include "coop/session/disconnect_edge.h"

#include <cstddef>
#include <cstdint>

namespace coop::net { class Session; }

namespace coop::laptop_power_intent {

// Keeps the session and registers the press gate. Idempotent: one attempt, its outcome said once. Game thread.
void Install(coop::net::Session* session);

// Host: runs the queued requests in order, each sender at a bounded rate from its own queue; a sender whose first
// pose has not arrived has no body to measure its reach from, and its requests wait for it. Once per pump tick.
void Tick(coop::net::Session& session);

// Host: a client's request from the wire. The role, the slot, the length and the value are checked here; a full queue
// refuses it. Game thread.
void OnReliable(coop::net::Session& session, const void* payload, size_t len, int senderSlot);

// Both edges: the counters, with one summary line. A sender's queue and its rate go with its occupant.
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

// This session's counts, for a drill. Every request the host took is exactly one of: a bad value, past the full
// queue, still queued, or served; a served one was performed, left unchanged or refused. Game thread.
struct Counts {
    // HOST
    uint64_t asked = 0;      // requests that reached the lane from a client
    uint64_t performed = 0;  // presses run that started a chain
    uint64_t unchanged = 0;  // a chain in flight, or the computer already at the value asked: answered with the level
    // HOST, refused by reason
    uint64_t badValue = 0, queueFull = 0, claimed = 0, outOfReach = 0, noComputer = 0, noChain = 0;
    uint64_t queueHigh = 0;  // the most requests one sender's queue has held
    // CLIENT
    uint64_t sent = 0;
};
Counts CountsNow();

}  // namespace coop::laptop_power_intent

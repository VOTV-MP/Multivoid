// coop/interactables/laptop_parts_reset.h -- the settings screen's reset of the base computer's loose parts is the
// host's to perform, and reaches everybody.
//
// The screen calls laptop_C::setPcPartsDefaults, which puts the case, keyboard, mouse, speaker and ZIP slot back at
// their places. On a client the call is refused at the script gate and asked of the host, which runs its own function
// for it from a bounded queue at a bounded rate. After the host's own run, a client's or its own, each named part
// (coop/props/named_child) coasts on the driven-prop stream, whose end carries its pose. A part in a hand stays with
// its holder. The game takes the reset from the settings screen anywhere, so no reach or claim is asked. The shape is
// the power button's (coop/interactables/laptop_power_intent). Game thread throughout.

#pragma once

#include "coop/session/disconnect_edge.h"

#include <cstddef>

namespace coop::net { class Session; }

namespace coop::laptop_parts_reset {

// Keeps the session and registers the gate on the reset. Idempotent: one attempt, its outcome said once. Game thread.
void Install(coop::net::Session* session);

// Host: runs the queued requests in order, each sender at a bounded rate from its own queue; a sender whose first
// pose has not arrived has no body, and its requests wait for it. Once per pump tick.
void Tick(coop::net::Session& session);

// Host: a client's request from the wire. The role, the slot, the length and the value are checked here; a full queue
// refuses it. Game thread.
void OnReliable(coop::net::Session& session, const void* payload, size_t len, int senderSlot);

// Both edges: the counters, with one summary line. A sender's queue and its rate go with its occupant.
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

}  // namespace coop::laptop_parts_reset

// coop/world/bury/bury_hole_client.h -- a client's end of the host's holes: what BuryState says of a hole, and what BuryAnswer says of a
// dig, reaches it here, after the receive boundary (coop/world/bury/bury_wire) has admitted it. The client counts what it hears; the
// copies and the refusal's text are the lane's next commits. Gameplay layer (principle 7); game thread.

#pragma once

#include "coop/world/bury/bury_wire.h"

namespace coop::bury_hole_client {

// One admitted hole op of BuryState from the host (CLIENT): HoleBorn, HoleGone or HoleDrainDone.
void OnMessage(const coop::bury_wire::Message& msg);

// One admitted BuryAnswer from the host (CLIENT).
void OnAnswer(const coop::bury_wire::Answer& answer);

}  // namespace coop::bury_hole_client

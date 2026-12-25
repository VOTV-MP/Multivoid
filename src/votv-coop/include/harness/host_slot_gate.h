// harness/host_slot_gate.h -- what a host session takes before it starts: the hosted save's lock, held for
// as long as the session runs, so two games on one PC cannot host one save. Every call is on the thread that
// runs the sessions, which owns the lock.

#pragma once

#include "coop/net/end_reason.h"

namespace harness::host_slot_gate {

// False when another game holds the hosted save, with the refusal in `why` when it is given. A New Game
// with no file yet has no save to hold.
bool Admit(coop::net::Refusal* why);

// The session is over, or never began. A no-op when nothing is held.
void Release();

}  // namespace harness::host_slot_gate

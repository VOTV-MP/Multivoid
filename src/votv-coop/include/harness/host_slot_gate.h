// harness/host_slot_gate.h -- what a host session waits for before it starts: the boot's move of the
// players' files to have ended, and the hosted save's lock, held for as long as the session runs, so two
// games on one PC cannot host one save. Every call is on the thread that runs the sessions, which owns
// the lock.

#pragma once

#include "coop/net/end_reason.h"

namespace harness::host_slot_gate {

// False when another game holds the hosted save, with the refusal in `why` when it is given, or when the
// process is shutting down. A New Game with no file yet has no save to hold.
bool Admit(coop::net::Refusal* why);

// The session is over, or never began. A no-op when nothing is held.
void Release();

}  // namespace harness::host_slot_gate

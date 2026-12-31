// coop/dev/kerfus_drill.h -- drill: a client turns the plain kerfur (the Kerfus) on through the host, and it follows
// that client, not the host (ini kerfus_drill=1 / env VOTVCOOP_KERFUS_DRILL; BOTH peers).
//
// The host stays put; in a world with no Kerfus it spawns one by the client, 5 m or more from itself. The client walks
// to it with the director and presses it as its E-press would (actionOptionIndex, action 8): its own copy must stay off
// until the host's state turns it on, else FAIL. The client then walks to a point 15 m off, 10 m from the host, where
// the Kerfus must settle within 2 m of it for 5 s: one that settles by the host is the defect (FAIL), by neither is
// INVALID. The host then possesses it, the haunting's own verb, to a point 15 m from the client, which walks back once
// the energy pin shows. The Kerfus must go off at least 6 m from where it settled, its copy moved by the host's drive
// stream (PASS); one that follows the client back, on, is FAIL. How far its wheel, an actor of its own, stands from its
// slot is logged and not judged. A step that cannot run, or runs out of its window, ends the drill INVALID.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::kerfus_drill {

// Cache the session, for the role. Called every pump tick from the dev wiring; idempotent. No-op when
// off.
void Install(coop::net::Session* session);

// Advance this peer's phase. Every pump tick in a world. Game thread.
void Tick();

// The session ended: back to the first phase.
void OnDisconnect();

}  // namespace coop::dev::kerfus_drill

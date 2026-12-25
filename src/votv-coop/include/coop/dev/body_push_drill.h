// coop/dev/body_push_drill.h -- drill: a body walks into a prop, and both peers' copies come to rest alike
// (ini body_push_drill=true / env VOTVCOOP_BODY_PUSH_DRILL; BOTH peers; default off).
//
// The host spawns a woodchipper on measured open ground, taller than the step the client's character climbs. The client's
// director walks it into the woodchipper five times, then the host's own player does once. At each push's rest the host compares
// both copies' rest poses (coop/dev/rest_compare), within 1 cm and 1 degree, and says which peer held the push's drive row: it
// must be the pusher's. As one client push's End lands, the host's own copy is given a speed: both must still rest alike.
// FAIL is said at the leg that rested past the bound or had the wrong row; INVALID when a step could not run, or too few
// pushes made contact and moved a copy. Reds, each its own run: body_push_claim_off (client), a push's row is the host's coast;
// body_push_off (host), which fails the host's own leg; client_end_coast_off (host), which fails the shove's push.
//
// The lean arm (body_push_lean, both peers): the client's player walks up against the prop as the host's row takes it after each
// push, stays there and pushes on from there.
// PASS: its copy was free for 1200 ticks each time. FAIL: the prop stands still, the client against it, and the host's row
// on it stays open. No rest is compared and the host does not push. Its red: client_end_still_off (host).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::body_push_drill {

// True when the row is set.
bool IsEnabled();

// Advance this peer's steps. Every pump tick in a world. Game thread.
void Tick(coop::net::Session* session);

// The session ended: back to the first step.
void OnDisconnect();

}  // namespace coop::dev::body_push_drill

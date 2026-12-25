// coop/dev/setdown_drill.h -- drill: a client lets a heavy prop go and walks into it; the host's row on it must end while the
// figure stands against it (ini setdown_drill=true / env VOTVCOOP_SETDOWN_DRILL; BOTH peers; default off).
//
// The host picks, from the live props, a heavy class, which the figure's capsule does not pass through, too tall to step up
// onto, and spawns one on measured open ground. The client takes it by its use key and lets it go, twice, each a case: clear
// (it steps back) is measured only; press (it walks up against the prop before it takes it, and into it after the let-go)
// is judged on the let-go's own row. The host logs, four times a second, its row on the prop, the body, the prop's motion, the
// client's figure and the contact between them, and one summary per case. PASS: the End of that row comes with the body
// awake; the client then stands, and the summary says whether the host's body slept or the guest's own row opened first and
// how far the body went from the End's pose. FAIL: the row stays open 850 ms on its own rest clock with the body awake and
// the guest within 150 cm. INVALID: a step could not run, no live prop fits, every class tried was refused at rest, the body
// slept first, the row was taken over with no End, the client's done line came first, or the clear case opened no row. Its
// red: still_end_off (host). With setdown_held (env VOTVCOOP_SETDOWN_HELD, BOTH peers) the run is one case instead: the client
// keeps the prop still in its hand, the host writes its copy 100 cm up, and the copy must come back to the hand.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::setdown_drill {

// True when the row is set.
bool IsEnabled();

// Advance this peer's steps. Every pump tick in a world. Game thread.
void Tick(coop::net::Session* session);

// The session ended: back to the first step.
void OnDisconnect();

}  // namespace coop::dev::setdown_drill

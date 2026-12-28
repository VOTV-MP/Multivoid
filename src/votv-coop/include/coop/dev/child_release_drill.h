// coop/dev/child_release_drill.h -- [dev] a let-go door is given its physics back once the prop it hangs on stands still, while
// that prop's stream is still open (`[dev] child_release_drill` on both; VOTVCOOP_CHILD_RELEASE_DRILL; one client).
//
// The HOST stands a microwave, opens its door and claims it for the driven-prop stream for the whole drill, so its End never
// comes. The CLIENT says when it holds the microwave under that stream. The host takes the door by its player's own grab, the
// client says that it sees the door in a hand, and the host lets go. The client then says what ended its door's wait
// (coop/props/prop_child_release): `rig: VERDICT child_release PASS` for the microwave standing still, FAIL for the bound, INVALID
// for anything else or a step that ended on no event. Red: child_still_off=1 (client).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::child_release_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: the steps start afresh.
void OnDisconnect();

}  // namespace coop::dev::child_release_drill

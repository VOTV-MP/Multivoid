// coop/dev/far_double_drill.h -- [dev] a friend's double on two peers (ini far_double_drill / env VOTVCOOP_FAR_DOUBLE_DRILL). The host
// orders its own twice; the client stands in the open and turns its look. `rig: VERDICT far-double` is the client's and
// `far-double-host` the host's. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::far_double_drill {

// Once per frame tail; one latched read when off.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::far_double_drill

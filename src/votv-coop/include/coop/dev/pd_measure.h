// coop/dev/pd_measure.h -- [dev] a measure of a hit the HOST runs on its own copy of a prop (`[dev] pd_measure=nest|bottle|skull|bench`
// on every peer; VOTVCOOP_PD_MEASURE; the host and the first client). The host spawns the prop before its player, waits for the
// client's copy to bind, then runs the damage on its own copy as the container break does, window by window, and logs what was
// born and what the prop's state is; the client logs what reached it in the same windows. It judges nothing: the run ends at the
// host's MEASURED line, and only a client that never binds the prop says INVALID.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::pd_measure {

// Per frame. A latched read when the measure is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: the steps and the words start over.
void OnDisconnect();

}  // namespace coop::dev::pd_measure

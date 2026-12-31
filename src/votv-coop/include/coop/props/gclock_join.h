// coop/props/gclock_join.h -- a grandfather clock does not strike at a join (CLIENT).
//
// prop_gclock_C strikes when the hour it struck last is not the world's, and a new copy has struck none: a joiner's clocks all
// struck in the middle of an hour, alone. While this client's world settles after its join, each clock's last struck hour is held
// at the world's, and the strike a save's clock began before this was watched is ended, its chime and its bells: the next one is
// the next hour's, with everyone's. A clock bought later strikes at its birth for all, as the host's does. The pendulum's phase
// stays each machine's own.

#pragma once

namespace coop::net { class Session; }

namespace coop::gclock_join {

// Store the session, time this client's world from its announce, and register the watch once. Every tick (subsystems::Install).
// Game thread.
void Install(coop::net::Session* session);

}  // namespace coop::gclock_join

// coop/dev/ping_perf.h -- [dev] WHAT DOES A PING COST A FRAME?
//
// Both players of a two-player session, `ping_perf=1` (env VOTVCOOP_PING_PERF) with `perf_probe=1`. The measure is the
// perf probe's own lines, its `ping` and `pingDraw` buckets: first six cooldowns with no mark, then six pings from each
// player on the cooldown, so marks are live on both screens. Each peer logs the start of each phase (idle, active, done)
// to bracket the probe's lines. The verdict `rig: VERDICT ping_perf PASS`, said by the host once both are done, says only
// that the run was measured; `INVALID` when fewer than six pings of either player became marks on his own screen.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::ping_perf {

// Once per game-thread pump tick. A no-op unless the row is on, and once done.
void Tick(coop::net::Session* session);

// `rig: READY <milestone>`: `hosting` starts the host's steps, `joined` the client's. Any thread (atomics only).
void OnMilestone(const char* milestone);

}  // namespace coop::dev::ping_perf

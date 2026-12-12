// coop/dev/prop_health_drill.h -- [dev] a prop's health crosses (`[dev] prop_health_drill=health_host|health_client|health_join`
// on the host and the client; VOTVCOOP_PROP_HEALTH_DRILL; one client, the join arm with --rejoin). Each arm says
// `rig: VERDICT prophealth-<host|client|join> PASS|FAIL|INVALID` and has a red. The damage is the game's own: comp_physicsImpact_C's
// impactDamage, called on the prop's component as its physics would. A verdict is decided by an event (the state engine's write onto
// the copy, the host's acceptance of the report, the game's own loadData on the joiner's copy, or a word the sender put behind
// the lane's own message); a bound only says INVALID.
//   health_host   -- the host damages a beer bottle; the client's copy reads the host's health at the write. Red prop_health_off.
//   health_client -- the client claims a beer bottle as its syncer and damages its own copy; the host's copy reads the client's health at
//                    the host's acceptance of the report. Red prop_health_off (on the client).
//   health_join   -- the host damages a beer bottle before the joiner's cut; the joiner reads it from the snapshot, and again after the
//                    game's own loadData ran on its copy. Red prop_health_init_order_off.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::prop_health_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: the steps start over (a host that damaged a bottle for a joiner keeps it).
void OnDisconnect();

}  // namespace coop::dev::prop_health_drill

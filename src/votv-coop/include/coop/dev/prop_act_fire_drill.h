// coop/dev/prop_act_fire_drill.h -- [dev] fire is the host's and every peer shows it (`[dev] prop_act_fire_drill=fire|firec|
// fireplayer|fireask|firejoin` on the host and the client; VOTVCOOP_PROP_ACT_FIRE_DRILL; one client, the join arm with --rejoin).
// Each arm says `rig: VERDICT actfire-<arm> PASS|FAIL|INVALID` and has a red. A verdict is decided by an event: the state engine's
// write of the host's fire onto the copy, the host's own call, or a marker the host sent behind the lane's own message; a bound
// only says INVALID. The arms are told in the row prop_act_fire_drill's text.
//   fire       -- the host lights a box, the client's copy shows it and runs none of its own, the host puts it out. Red
//                 fire_client_runs_on.
//   firec      -- a bomb bottle broken on the host: the client's fire_C mirror has the host's extent, size and rate. Red fire_birth_off.
//   fireplayer -- the host's fire reaches the client's puppet: the client's own player burns. Red fire_player_off.
//   fireask    -- the client's lighter on a paper: the host's copy burns and the client's copy shows it. Red fire_ask_off.
//   firejoin   -- a joiner sees a fire the host lit before its cut. Red prop_act_snapshot_off.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::prop_act_fire_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: the steps start over (a host that lit a fire for a joiner keeps it).
void OnDisconnect();

}  // namespace coop::dev::prop_act_fire_drill

// coop/dev/prop_act_port_drill.h -- [dev] the families ported from Ghezra/Multivoid's prop verb lane onto prop_act (`[dev]
// prop_act_port_drill=<arm>[,<arm>...]` on every peer; VOTVCOOP_PROP_ACT_PORT_DRILL; the host and BOTH clients). Each family's
// drill file (coop/dev/prop_act_port_drill_<family>.cpp) registers its arms. The host spawns the arm's props ahead of its player;
// the first client (the asker) is walked to each by the director and presses the game's own verb on its copy; the second (the
// witness) is the copy whose state is judged, and the joiner of the join arm. Each arm says `rig: VERDICT actport-<arm>
// PASS|FAIL|INVALID`; its red is told in the row prop_act_port_drill's text. A bound only says INVALID.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::prop_act_port_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: the walks are cancelled and the steps start over (a host keeps the props for a joiner).
void OnDisconnect();

}  // namespace coop::dev::prop_act_port_drill

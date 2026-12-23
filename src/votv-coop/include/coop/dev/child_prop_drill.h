// coop/dev/child_prop_drill.h -- [dev] a bunkhouse door the host breaks or burns, and one a client breaks, go on every
// player's machine, for a joiner and for one who rejoins a host that was alone (coop/props/child_prop_break). Row
// child_prop_drill, reds child_prop_break_off, child_prop_swing_ask_off and child_prop_alone_wipe. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::child_prop_drill {

void Tick(coop::net::Session* session);
void OnDisconnect();

}  // namespace coop::dev::child_prop_drill

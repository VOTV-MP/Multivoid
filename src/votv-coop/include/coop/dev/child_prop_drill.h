// coop/dev/child_prop_drill.h -- [dev] a bunkhouse door the host breaks, and one a client breaks, go on every player's
// machine and for a joiner (coop/props/child_prop_break). Row child_prop_drill, red child_prop_break_off. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::child_prop_drill {

void Tick(coop::net::Session* session);
void OnDisconnect();

}  // namespace coop::dev::child_prop_drill

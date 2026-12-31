// coop/dev/hand_tool_drill.h -- the held tools' drill (coop/props/hand_tool_show), on every peer with the same
// hand_tool_drill value: play (a host and one client: a flame, a crank, an arir gun opened, fired at a rock, put into the
// inventory and taken out again open by the game's own verbs, and fired at the host's player), join (a host and two
// clients, the second joining while the first's flame is lit) and throw (a host and one client: a gun the client syncs
// hits hard and the host fires it); all runs play and then throw. The host says `rig: VERDICT htool PASS|FAIL|INVALID`.
#pragma once

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::dev::hand_tool_drill {

// Per gameplay tick; a single read when the row is off.
void Tick(coop::net::Session* s);

void OnDisconnect();

}  // namespace coop::dev::hand_tool_drill

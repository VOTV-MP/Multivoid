// coop/dev/build_place_drill.h -- [dev] the drill of a guest's walls and nails (coop/building/build_place, wall_act). Ini
// build_place_drill / env VOTVCOOP_BUILD_PLACE_DRILL on both peers (a host and one guest), VOTVCOOP_CAN_DIR absolute; the
// drill sets the custom content rule on. The guest holds each tool and presses its own button; the host leads, judges
// both worlds and alone says `rig: VERDICT build-place PASS|FAIL|INVALID`. Each leg says one line `build-place: leg <name> ...`;
// build_place_drill_legs names the legs to run (empty: all).
//   wall: a wall drawn with the wall builder stands on both, once. dismantle: the builder's run and press takes it down.
//   fix: a wallfixer's stroke mends the host's wall. farfix: a stroke on a wall the host moved out of reach is refused and
//   its unit of concrete is back in the tool. nail, pin, gun, hammer: each tool's nail stands on both, once, with no
//   loose nail left. switch: a nailgun's nail whose shooter has put the gun away. held: a nail in a box the guest carries is
//   refused. pushed: a nail in a box the guest has just set moving stands. missed: a nail asked for in open air comes back to the
//   guest's pocket once, and no loose nail lies. far, notool, junk: an ask sent past the guest's own tools is refused.
// Reds (build_place_red on the peer it names): ask_off (guest: wall, fix, nail), dismantle_off (guest: dismantle, whose wall
// the guest's asks built), tool_off (host: notool), reach_off (host: far), held_off (host: held), push_off (host: pushed), memory_off (host: switch), drop_scope_off (host: missed).

#pragma once

#include <windows.h>

namespace coop::dev::build_place_drill {

// The drill's thread, spawned by the harness when the row is not off; one per process, the role read from the config.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::build_place_drill

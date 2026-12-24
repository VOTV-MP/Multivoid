// coop/dev/dish_server_drill.h -- [dev] the drill of the servers' respawn and the settings' repair buttons (the
// dish_server_drill row, VOTVCOOP_DISH_SERVER_DRILL). The host drives, the guest runs the host's commands, and the
// host alone says `rig: VERDICT dish_server_drill`. MUTATES the world. Values:
//
//   measure        both peers: reads what the dishes' respawnServer does to the farm, printed as `dish_server_drill:
//                  TABLE <name> box|dish|sum ...` lines, and judges nothing. The guest's own press is refused unless
//                  gate_red=1 on it.
//   repair         both peers: the respawn converges, later changes land, a guest's press changes nothing, the host's
//                  deletes reach the guest, a box missing on one peer harms nobody, a relaunched guest is current. An
//                  absence is judged after a marker on a level box. Red arms: farm_red=list, gate_red=1 on the guest.
//   repair_join    both peers: a press, then the relaunched guest's row alone; under farm_red=list it is that row's red.
//   repair_alone   a host with no guest: the three presses do the game's work, and it holds after a save and reload.
//
// The two-peer values need the rig's --rejoin at `dish_server_drill: the guest is ready to be relaunched`.

#pragma once

#include <windows.h>

namespace coop::dev::dish_server_drill {

// The drill's thread, spawned by the harness when the row is set; one per process, the role read from the config.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::dish_server_drill

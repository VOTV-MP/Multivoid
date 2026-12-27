// coop/dev/rod_strike_drill.h -- [dev] the drill of a guest's lightning rod (coop/world/rod_strike). Ini rod_strike_drill /
// env VOTVCOOP_ROD_STRIKE_DRILL on both peers (a host and one guest), VOTVCOOP_CAN_DIR absolute. The host leads and alone
// says `rig: VERDICT rod-strike PASS|FAIL|INVALID`; each leg says one line `rod-strike: leg <name> ...`. `green` runs all
// but `third`, a leg's own name runs that one.
//   strike: the guest holds a rod and presses its button; one strike and its blast come in the host's world where the guest
//   saw it, and the guest sees one bolt, not two. notool: an ask sent with a crowbar in the hand is refused. below: an ask for
//   a place under the map is refused. burst: of sixteen asks at once some are made and the rest refused. third: the strike
//   leg once a third player (no drill row set) is in the world; read `weather: lightning Apply spawned` in that player's log,
//   which strike_red=no_send on the host must take away.
// Reds (rod_strike_red on the peer it names): ask_off (guest: strike), echo (host: strike), hand_off (host: notool), place_off
// (host: below), pace_off (host: burst).

#pragma once

#include <windows.h>

namespace coop::dev::rod_strike_drill {

// The drill's thread, spawned by the harness when the row is not off; one per process, the role read from the config.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::rod_strike_drill

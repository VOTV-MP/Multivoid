// coop/dev/arir_rep_drill.h -- [dev] the drill of the Arirals' reputation (coop/world/arir_rep_sync). Ini arir_rep_drill /
// env VOTVCOOP_ARIR_REP_DRILL on both peers (a host and one guest), VOTVCOOP_CAN_DIR absolute. The host leads and alone
// says `rig: VERDICT arir-rep PASS|FAIL|INVALID`; each leg says one line `arir-rep: leg <name> ...`. `green` runs all but
// `third`, a leg's own name runs that one. What a change must come to is measured first, by the host making it itself.
//   value: a change the host makes is on the guest; one the guest's own game makes moves neither. swing: the guest swings
//   an axe beside the following Ariral, held where it is put, and both hold the two off; a press with its copy past 500 cm
//   is INVALID, and a swing that told nothing fails with what the lane read of it. notool: a swing told with an empty hand
//   is refused.
//   far: one beside an Ariral out of reach is refused. burst: of sixteen told at once some run and the rest are refused.
//   third: the host's value moves after it has taken a third player's world (the drill row set there too, three peers) and
//   before that player is ready, and the third player, which runs no turns, must then hold it.
// Reds (arir_rep_red on the peer it names): own (guest: value), ask_off (guest: swing), hand_off (host: notool),
// reach_off (host: far), pace_off (host: burst), join (host: third).

#pragma once

#include <windows.h>

namespace coop::dev::arir_rep_drill {

// The drill's thread, spawned by the harness when the row is not off; one per process, the role read from the config.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::arir_rep_drill

// coop/dev/arir_rep_drill.h -- [dev] the drill of the Arirals' reputation (coop/world/arir_rep_sync). Ini arir_rep_drill /
// env VOTVCOOP_ARIR_REP_DRILL on both peers (a host and one guest), VOTVCOOP_CAN_DIR absolute. The host leads and alone
// says `rig: VERDICT arir-rep PASS|FAIL|INVALID`; each leg says one line `arir-rep: leg <name> ...`. `green` runs all but
// `third`, a leg's own name runs that one. What a change must come to is measured first, by the host making it itself.
//   value: a change the host makes is on the guest; one the guest's own game makes moves neither. wake: the guest sleeps and
//   wakes at the scale's top end, and both hold the wake's five. swing: the guest swings an axe beside the following Ariral,
//   and both hold the two off. notool: a swing told with an empty hand is refused. far: one beside an Ariral out of reach is
//   refused. burst: of sixteen told at once some run and the rest are refused. third: once a third player (no drill row set)
//   is in the world its log must say `the host's reputation` was written in, with the host's value.
// Reds (arir_rep_red on the peer it names): own (guest: value), wake_off (host: wake), ask_off (guest: swing), hand_off
// (host: notool), reach_off (host: far), pace_off (host: burst).

#pragma once

#include <windows.h>

namespace coop::dev::arir_rep_drill {

// The drill's thread, spawned by the harness when the row is not off; one per process, the role read from the config.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::arir_rep_drill

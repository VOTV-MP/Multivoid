// coop/dev/show_drill.h -- [dev] the drill of the creature shows (row show_drill = off | on | alone | looks): what a
// host creature shows against what its mirror on a guest played. `on` drives two games with one rejoin of the guest
// (VOTVCOOP_CAN_DIR on both): a zombie acting, a helmeted one struck until its helmet falls, a fossilhound and a Geom
// Octa acting, an Octa acting inside its birth, then the states a joiner and a late bind are given. `alone` is one host
// with no guest, whose creature shows nothing is taken from. `looks` drives two games with one rejoin as well and
// judges on the actors whether the guest's copies look like the host's creatures (show_drill_looks.cpp). All end with
// `rig: VERDICT show PASS|FAIL|INVALID`. show_drill_red breaks one part each (coop/dev/show_red.h). Coop layer, dev
// only.

#pragma once

#include <windows.h>

namespace coop::dev::show_drill {

void OnBoot();  // the frame count the drill waits on, when the row is on

// The drill's thread.
DWORD WINAPI Thread(LPVOID);

}  // namespace coop::dev::show_drill

// coop/dev/settings_check_drill.h -- [dev] the proof of the Settings file dialog (ui/settings_check_dialog). One peer at
// the main menu, row settings_check_drill with drill_cursor=1. The sweep and the tidy are pointed at a file the drill writes
// (coop::config_review::DevUseFile), the dialog checks again on the menu's own tick, and the drill judges, in order:
//   a  a file holding a retired key alone: nothing opens.
//   b  a differing duplicate, an invalid value, an unknown key and a retired key: the dialog names three, and
//      neither the unknown key's value nor the retired key.
//   c  a posted click on Tidy up the file: the dialog says the file is tidy, and the file holds the first duplicate live,
//      the other lines as comments, and every line it had.
//   d  a posted click on Back: no dialog, and multivoid.ini is as it was.
//   e  the findings just answered do not open it again, and the answer stands in multivoid.ini (settings_told).
//   f  one of them changed: it opens; a posted Enter does nothing, a posted Escape answers it.
//   g  with another dialog up it waits, and shows once that one is answered.
//   h  a password written twice: the dialog does not show it, and another password does not change the kept answer.
// It asks the runner for a picture in b and in c, and says `rig: VERDICT settings-check PASS|FAIL|INVALID`. The row is
// off|on|red; red makes the tidy leave the differing duplicate, which fails c; the steps after c have no red.

#pragma once

#include <windows.h>

namespace coop::dev::settings_check_drill {

// The drill's thread, spawned by the harness for a menu launch when the row is not off.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::settings_check_drill

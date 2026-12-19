// coop/dev/direct_password_drill.h -- [dev] DOES A REFUSED DIRECT JOIN BRING THE PLAYER BACK TO THE JOIN BY ADDRESS WINDOW?
// Run on the CLIENT at the main menu, with the `drill_cursor` row on, no net.role and the browser not auto-opened, against a
// host locked with a password. The drill opens the Join by address window the way a player does, empties the address box
// (it holds the remembered address), types net.peer:net.port, Tabs to the password box, empties it, types nothing (`missing`)
// or a password the host does not hold (`wrong`), clicks the confirm button and watches the end state. Every menu tick it logs,
// on a change only, whether the end-reason modal is pending, a direct-window attempt is in flight and the direct window is open.
//   PASS     the window was closed by the join and is open again for 2 ticks with the modal never pending, its status line the
//            catcher's for the arm, and its address box holding the address.
//   FAIL     the end-reason modal opened (red: `password_catcher_off`, the listener unregistered), the reopened window reads
//            another line or address, the host admitted the join, or the click was read and no join started.
//   INVALID  a wait on the window or the refusal past its bound, or the menu rebuilt under the drill.
// Says `rig: VERDICT direct-password PASS|FAIL|INVALID` and `DIRECT PASSWORD <arm> PASS|FAIL|INVALID`, then goes on logging
// until the bound. A second red is the host's: an unlocked host admits the join and the arm says FAIL.

#pragma once

namespace coop::dev::direct_password_drill {

// Once per main-menu tick with the ui_menu_C. A no-op unless `direct_password_drill` names an arm. Game thread.
void Tick(void* menu);

// True when the red arm asks the Join by address window not to register its refusal listener. Latched on first call.
bool CatcherOff();

}  // namespace coop::dev::direct_password_drill

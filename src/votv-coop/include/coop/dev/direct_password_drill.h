// coop/dev/direct_password_drill.h -- [dev] WHAT A REFUSED DIRECT JOIN LEAVES BEHIND, THROUGH THE REAL JOIN BY ADDRESS SCREEN.
// Run on the CLIENT at the main menu, with the `drill_cursor` row on, no net.role and the browser not auto-opened, against
// a host that is locked (net.lobby_locked=1, net.lobby_password=<any>). The drill opens the browser and the Join by address
// window the way a player does, clicks the address box with the held pointer, empties it with Backspaces (it holds the
// remembered address), types net.peer:net.port as posted characters, then Tabs to the password box, empties it the same way, and
//   missing  types nothing in it;  wrong  types a password the host does not hold;
// then walks the pointer onto the window's confirm button and clicks it. The refusal that comes back is the thing measured:
// each menu tick it logs, on a transition only, whether the end-reason modal is pending, whether the screen's origin is armed
// and whether the direct window is open (`direct_password_drill: state ...`), from the click until the bound.
//   PASS     a refusal of the password family arrived with the origin armed.
//   FAIL     the host admitted the join (it wanted no password), the refusal was another reason, the origin was not armed
//            when it arrived, or the click was read and the screen's confirm never armed the origin.
//   INVALID  a wait on the window or the refusal past its bound, or the menu rebuilt under the drill.
// Says `rig: VERDICT direct-password PASS|FAIL|INVALID` and the line `DIRECT PASSWORD <arm> PASS|FAIL|INVALID`, then goes on
// logging the states until the bound. Its red is the host's: an unlocked host admits the join and the arm says FAIL.

#pragma once

namespace coop::dev::direct_password_drill {

// Once per main-menu tick with the ui_menu_C. A no-op unless `direct_password_drill` names an arm. Game thread.
void Tick(void* menu);

}  // namespace coop::dev::direct_password_drill

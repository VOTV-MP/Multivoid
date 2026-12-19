// coop/dev/offline_drill.h -- [dev] DOES THE OFFLINE SWITCH KEEP A CLIENT OFF OUR SERVERS, AND DOES THE GAME STILL PLAY BY ADDRESS?
//
// Run on a CLIENT at the main menu (no net.role, VOTVCOOP_MENU_PROCEED=1, drill_cursor on, browser_autoopen off) with
// net.online_services off and dev.public_master_override at a fixture that counts every request, against a host that hosts
// direct and unlisted. `offline_drill` arms it and `offline_drill_addr` is the host's address. Steps, each waiting on a state:
//   1  opens the browser, clicks the Custom tab and then Public with posted window messages (the notice is said on a
//      transition only) and waits for the list's off notice. Public chosen and not off says FAIL at once: the red ending.
//   2  clicks Update list and waits for the click's own outcome.
//   3  closes the browser with its Back button, queues a join that needs the relay the way a menu join queues
//      (session_manager::QueueDrillStart), and waits for BOTH the refusal (MV-J34) and the browser the refused join opens
//      again, showing the notice. Then it dismisses the dialog.
//   4  dials the host's address and waits for `rig: READY joined`, then says `rig: VERDICT offline PASS`.

#pragma once

// A LEAK line said in-process (online_services::LeakCount), a join refused under another code, a session started by the
// latched join and a failed dial say FAIL at once and run no later step. Every wait ends INVALID, naming it, past a bound:
// 90 s per browser step and 300 s for the join while the menu stands (the rig bounds the load).
// The rig reads the fixture's request count after the peers are gone.

namespace coop::dev::offline_drill {

// Once per native-browser menu tick. `menu` is the ui_menu_C, `shown` whether the browser says it is open. A no-op unless the row
// is on, and once the verdict is said. Game thread.
void Tick(void* menu, bool shown);

// The menu instance the run was on is gone: a run holding the pointer says INVALID and gives it back. Game thread.
void OnMenuGone();

// `rig: READY <milestone>`: `joined` ends the run, since the menu that ticks the steps is gone by then. Game thread.
void OnMilestone(const char* milestone);

}  // namespace coop::dev::offline_drill

// coop/dev/browser_filter_drill.h -- [dev] the proof of the server browser's checkboxes ("Hide incompatible", "Hide locked").
//
// Run solo at the main menu (no session), native browser built, `net.master_custom` pointed at a master that lists lobbies of
// both kinds (the rig's fake master: --mismatch-every makes some a different game, every fifth is locked). The drill opens
// the browser the way the MULTIPLAYER button does and presses the boxes as a player does, without touching the OS cursor
// (it belongs to the person at the machine): WM_MOUSEMOVE, WM_LBUTTONDOWN and WM_LBUTTONUP are posted to the game window in client pixels
// (ui/native_pointer holds the pointer for them), the move corrected until the screen's own hit test finds the box. On the
// box the status pane must explain it; after each press the drill reads the state, the ini file and the list: the rows
// the list shows and hides must equal what the master's own rows give under the boxes' state, counted by the drill from
// the row fields (the equality rule of the Join gate). At the end the pointer leaves and the pane drops the explanation.
//   green    both boxes cleared first; incompatible on, off; locked on; both on.
//   tabs     the master tab that is not chosen is pressed; the arm passes when it becomes the chosen one.
//   row      the list's second row is pressed once it reads hovered; the arm passes when its lobby becomes the chosen one.
// Persistence is proved as the write, the ini file after each press (the boot read is the layered read every row shares).
// Run with drill_cursor=1: a tab, a box and a row are UButtons, which hover and click only while Slate sees the held pointer.
#pragma once

// The line is `rig: VERDICT browser-filter PASS|FAIL|INVALID`. Every wait ends INVALID, naming it, past a bound, and a FAIL
// runs no later leg. A press whose effect is missing says FAIL the moment its click has been handled
// (posted_click::ClickHandled). A master whose rows cannot tell the boxes apart (no incompatible, no locked, or nothing
// left) is INVALID, and so is the `tabs` arm when the tab it would press is the production master, and a run without
// drill_cursor. The `row` arm is INVALID, not FAIL, when the list shows fewer than two servers, when a row was chosen before
// the press, and when the pointer is on the row and the list never reads it as hovered (Slate raised no event on a button in
// the list's scroll box, so the click was never given a chance); it is FAIL when the click was handled and the row was not
// chosen, or another lobby was.

namespace coop::dev::browser_filter_drill {

// What a red arm switches off, at its site in ui/server_browser_filter, so its first press of that kind fails on its own
// leg: Incompatible and Locked leave the box's lobbies in the list (the state changes, the list does not: legs 0 and 2),
// Persist skips the ini write (leg 0, the file check), Hint sets no explanation on the pane (leg 0, the hover wait).
enum class Fix { Incompatible, Locked, Persist, Hint };

// True when the run's red arm names `fix`: the production line then takes the broken path. Latched on first call; false in
// every other arm and with the row off.
bool Disabled(Fix fix);

// True when the red row `browser_filter_bind_off` asks the browser's master tabs, filter boxes and list rows to be built
// without catching their clicks; run with `green`, `tabs` or `row`, the first press is handled with no effect and must say
// FAIL. Latched on first call; false with the row off. Game thread.
bool BindOff();

// Once per native-browser menu tick. `menu` is the ui_menu_C, `shown` whether the browser says it is open. A no-op with
// the row off or once the verdict is said. Game thread.
void Tick(void* menu, bool shown);

// The menu instance the run was on is gone (the browser tears its screen down): a run holding the pointer says INVALID and
// gives the pointer back, since no tick will come to do it. Game thread.
void OnMenuGone();

}  // namespace coop::dev::browser_filter_drill

// coop/dev/browser_state_drill.h -- [dev] the proof of the native browser's menu-state fixes.
//
// Run solo at the main menu (no session), native browser built. The drill judges six legs, each decided where it
// is read; a FAIL runs no later leg. It opens the browser the way the MULTIPLAYER button does, after:
//   prior  a Show whose read works but names no page to return to must not open; the next good read opens it.
//   block  the game reports the MULTIPLAYER button HitTestInvisible once the native browser shows (via reflection).
//   hold   one failed read of the switcher's index leaves the browser shown (it read as -1, "moved off", and closed it).
//   leave  a real move of the switcher to another page still closes it, so the hold is no blanket refusal.
//   hide   a Hide whose own read fails holds, then restores the page (it closed on its own page, and was revived).
//   bound  reads failing for good, at the tick and at a held Hide, make it give its latch up within the owner's bound.
// The line is `rig: VERDICT browser-state PASS|FAIL|INVALID`; every wait ends INVALID, naming it, past a bound. The
// row is off|green|red_prior|red_block|red_hold|red_hide|red_bound; a red arm switches one fix off at its site and
// fails on its own leg. The fixes live in ui/native_screen_page (the one page owner of the four screens).
#pragma once

namespace coop::dev::browser_state_drill {

// Which fix a red arm switches off.
enum class Fix { Block, Hold, Hide, Bound, Prior };

// True when the run's red arm names `fix`: the production line then takes the path it took before the fix.
// Latched on first call; false in every other arm and with the row off.
bool Disabled(Fix fix);

// Consumed by native_screen::BeginMenuTick: true once after the drill asks for a failed read (and every tick
// while the bound leg runs), so the tick's
// switcher index read goes through umg::SwitcherIndex with no switcher, a real failed read. Game thread.
bool TakeFailedRead();

// The same for a screen's Hide (and every hide-time read while the bound leg runs): consumed by the page
// owner's hide. Game thread.
bool TakeFailedHideRead();

// Consumed by the page owner's Show: true once after the drill asks, so that Show's read works but answers
// the screen's own page, which leaves no page to return to. Game thread.
bool TakeUnusablePriorRead();

// Once per native-browser menu tick, after the browser's own build and open intent. `menu` is the ui_menu_C,
// `switcher` its sub-screen layer, `shown` whether the browser says it is open. A no-op with the row off or once
// the verdict is said. Game thread.
void Tick(void* menu, void* switcher, bool shown);

}  // namespace coop::dev::browser_state_drill

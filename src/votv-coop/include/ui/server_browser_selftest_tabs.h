// ui/server_browser_selftest_tabs.h -- the master-tab phases of the browser's driven self-check
// (TABS and TABS BACK), split out of server_browser_selftest.cpp, which owns the phase counter,
// the cursor and the clock. Game thread only.

#pragma once

namespace ui::server_browser_selftest::tabs {

// The aim of a tab click: the first click goes to the slot not shown, the second back to the one
// that was. Fills the tab's centre in desktop pixels and returns true; on false the verdict is
// already logged and the phases are to be skipped.
bool Aim(bool toOther, float& absX, float& absY);

// The verdict of the click just made, from the whole path: the choice, the ini line a restart
// reads it back from, and what the screen shows for that slot. False while the list is not there
// yet and `holdExpired` is false (the caller asks again next tick); true once the verdict is logged.
bool Verify(bool toOther, bool holdExpired);

}  // namespace ui::server_browser_selftest::tabs

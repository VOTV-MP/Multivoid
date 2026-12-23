// ui/server_browser_selftest_tabs.h -- the master-tab phases of the browser's driven self-check
// (TABS and TABS BACK), split out of server_browser_selftest.cpp, which owns the phase counter
// and the clock. Game thread only.

#pragma once

namespace ui::server_browser_selftest::tabs {

// Before a tab click: the first click goes to the slot not shown, the second back to the one that
// was. Checks the tabs and notes what the click must change; on false a TABS FAIL is already
// logged and the drill is to stop there.
bool Prepare(bool toOther);

// The tab that click goes to.
void* Target(bool toOther);

enum class Verdict {
    Waiting,   // nothing is decided yet: ask again next tick
    Passed,    // TABS PASS / TABS BACK PASS is logged; the next phase may run
    Stopped,   // TABS FAIL or TABS INVALID is logged; the drill ends here
};

// The verdict of the click just made, from the whole path: the choice, the ini line a restart
// reads it back from, and what the screen shows for that slot. It is decided on the event: the
// slot's list arrived with names the other tab did not hold (PASS), the wrong list arrived or the
// master failed to answer (FAIL). `holdExpired` (the wait's bound) only turns "still undecided"
// into an INVALID, never a FAIL or a PASS.
Verdict Verify(bool toOther, bool holdExpired);

}  // namespace ui::server_browser_selftest::tabs

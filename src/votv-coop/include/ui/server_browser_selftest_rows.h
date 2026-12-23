// ui/server_browser_selftest_rows.h -- the row and pick phases of the browser's driven self-check
// (CONNECT, ROW HOVER, ROW SELECT, ROW SELECT CONNECT, DETAILS COLUMN and the ROW SKIN shots),
// split out of server_browser_selftest.cpp, which owns the phase counter and the clock. Game
// thread only.

#pragma once

#include "ui/server_browser_selftest_phase.h"   // Frame, the posted input

#include <cstdint>

namespace ui::server_browser_selftest {

// Phase numbers of the phases this file runs.
// CONNECT is read after the action bar, before the master tabs, while nothing is selected.
constexpr int kActConnCheck   = 24;
// Row hover and selection, before Back: a browser whose rows cannot be picked is not a browser.
constexpr int kRowMove        = 44;
constexpr int kRowRead        = 45;   // WAITING for the pointer and the row's hover
constexpr int kRowClick       = 46;
constexpr int kRowVerify      = 47;
// Then hold still twice, so a capture shows what the two state channels drew: ROW SELECT PASS
// proves the state changed and says nothing about pixels. Shot A parks the cursor on a row that
// is not the selected one (dark amber with a grey frame, the hovered row yellow, idle rows between);
// shot B moves it back onto the selected row, which must stay dark amber with no yellow frame. Each
// holds kShotHoldMs, the window the rig's 3 s capture poll needs.
constexpr int kSkinAimOther   = 48;
constexpr int kSkinHoldOther  = 49;  // HOLDING -- wall clock
constexpr int kSkinAimSelf    = 50;
constexpr int kSkinHoldSelf   = 51;  // HOLDING -- wall clock

namespace rows {

enum class Flow {
    Advance,       // the phase is done: the counter moves on
    Hold,          // the phase waits (a click, a hover, a shot's hold): ask again next tick
    SkipToClick,   // a precondition is missing and its SKIP or INVALID is logged: jump past the row phases, to the pane shots
};

// One tick of the phase `step` (one of the numbers above). `holdUntilMs` is the ladder's shared
// hold; a phase that takes a shot raises it by kShotHoldMs.
Flow Run(int step, void* list, uint64_t nowMs, uint64_t& holdUntilMs);

}  // namespace rows
}  // namespace ui::server_browser_selftest

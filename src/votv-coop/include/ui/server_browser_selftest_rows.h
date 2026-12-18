// ui/server_browser_selftest_rows.h -- the row and pick phases of the browser's driven self-check
// (CONNECT, ROW HOVER, ROW SELECT, ROW SELECT CONNECT, DETAILS COLUMN and the ROW SKIN shots),
// split out of server_browser_selftest.cpp, which owns the phase counter, the clock and the
// cursor. Game thread only.

#pragma once

#include <cstdint>

namespace ui::server_browser_selftest {

// Phase numbers of the phases this file runs; the schedule's other numbers sit in
// server_browser_selftest.cpp, and the two sets interleave in one counter.
// CONNECT is read after the action bar, before the master tabs, while nothing is selected.
constexpr int kActConnCheck   = 112;
// Row hover and selection, before Back: a browser whose rows cannot be picked is not a browser.
constexpr int kRowMove        = 172;
constexpr int kRowRead        = 180;
constexpr int kRowDown        = 182;
constexpr int kRowUp          = 186;
constexpr int kRowVerify      = 190;
// Then hold still twice, so a capture shows what the two state channels drew: ROW SELECT PASS
// proves the state changed and says nothing about pixels. Shot A parks the cursor on a row that
// is not the selected one (dark amber with a grey frame, the hovered row yellow, idle rows between);
// shot B moves it back onto the selected row, which must stay dark amber with no yellow frame. Each
// holds kShotHoldMs, the window the rig's 3 s capture poll needs.
constexpr int kSkinAimOther   = 191;
constexpr int kSkinHoldOther  = 192;  // HOLDING -- wall clock
constexpr int kSkinAimSelf    = 193;
constexpr int kSkinHoldSelf   = 194;  // HOLDING -- wall clock

constexpr uint64_t kShotHoldMs = 6000;   // mp.py polls the log every 3 s

// Place the pointer at a point in Slate's absolute space (desktop pixels). Defined in
// server_browser_selftest.cpp, which every aim of the ladder goes through.
void PlaceCursorOnAbsolute(float absX, float absY);

namespace rows {

enum class Flow {
    Advance,       // the phase is done: the counter moves on
    Hold,          // the phase waits (a shot's hold): ask again next tick
    SkipToClick,   // a precondition is missing and its SKIP is logged: jump to the Back click phases
};

// One tick of the phase `step` (one of the numbers above). `holdUntilMs` is the ladder's shared
// hold; a phase that takes a shot raises it by kShotHoldMs.
Flow Run(int step, void* list, uint64_t nowMs, uint64_t& holdUntilMs);

}  // namespace rows
}  // namespace ui::server_browser_selftest

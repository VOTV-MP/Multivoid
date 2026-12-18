// ui/server_browser_selftest_table.h -- the table phases of the browser's driven self-check: TABLE SORT (a header click sorts
// the rows, a second one reverses them) and SEARCH (typed characters narrow the rows, Backspaces bring them back), each
// with a real pointer click and real window messages. Split out of server_browser_selftest.cpp, which owns the phase counter,
// the clock and the cursor. Game thread only.

#pragma once

#include "ui/server_browser_selftest_phase.h"

namespace ui::server_browser_selftest::table {

// Phase numbers of the phases this file runs: between the action bar and the master tabs, while nothing is picked (a search
// that leaves the pick out clears it, and the row phases below pick one themselves).
constexpr int kSortRead   = 113;
constexpr int kSortAim1   = 114;
constexpr int kSortDown1  = 115;
constexpr int kSortUp1    = 116;
constexpr int kSortVerify1 = 117;
constexpr int kSortAim2   = 118;
constexpr int kSortDown2  = 119;
constexpr int kSortUp2    = 120;
constexpr int kSortVerify2 = 121;
constexpr int kFindAim    = 122;
constexpr int kFindDown   = 123;
constexpr int kFindUp     = 124;
constexpr int kFindType   = 125;
constexpr int kFindVerify = 126;
constexpr int kFindBack   = 127;
constexpr int kFindRestore = 128;
constexpr int kTableDone  = 129;

inline bool Owns(int step) { return step >= kSortRead && step <= kTableDone; }

// One tick of the phase `step`.
Move Run(int step, const Frame& f);

// The red arm: the dev row `browser_table_red` asks the screen to be built with its sortable headers and its search box
// deaf, so the phases above, run on that build, say FAIL. Latched on first call; false with the row off.
bool Red();

}  // namespace ui::server_browser_selftest::table

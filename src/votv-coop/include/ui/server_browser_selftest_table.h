// ui/server_browser_selftest_table.h -- the table phases of the browser's driven self-check: TABLE SORT (a header click sorts
// the rows, a second one reverses them) and SEARCH (typed characters narrow the rows, Backspaces bring them back), each
// with a posted click and posted keys. Split out of server_browser_selftest.cpp, which owns the phase counter and the clock.
// Game thread only.

#pragma once

#include "ui/server_browser_selftest_phase.h"

namespace ui::server_browser_selftest::table {

// Phase numbers of the phases this file runs: between the action bar and the master tabs, while nothing is picked (a search
// that leaves the pick out clears it, and the row phases below pick one themselves).
constexpr int kSortRead    = 25;
constexpr int kSortClick1  = 26;
constexpr int kSortVerify1 = 27;
constexpr int kSortClick2  = 28;
constexpr int kSortVerify2 = 29;
constexpr int kFindClick   = 30;
constexpr int kFindType    = 31;
constexpr int kFindVerify  = 32;
constexpr int kFindBack    = 33;
constexpr int kFindRestore = 34;
constexpr int kTableDone   = 35;

inline bool Owns(int step) { return step >= kSortRead && step <= kTableDone; }

// One tick of the phase `step`.
Move Run(int step, const Frame& f);

}  // namespace ui::server_browser_selftest::table

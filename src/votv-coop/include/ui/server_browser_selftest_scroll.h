// ui/server_browser_selftest_scroll.h -- the scroll phases of the browser's driven self-check (SCROLL CONTROL and the
// WHEEL VERDICT), split out of server_browser_selftest.cpp, which owns the phase counter, the clock and the cursor.
// Game thread only.

#pragma once

#include "ui/server_browser_selftest_phase.h"

namespace ui::server_browser_selftest::scroll {

// Phase numbers of the phases this file runs; the schedule's other numbers sit in the ladder and the other phase
// files, and the sets interleave in one counter.
constexpr int kScrollWait = 0;   // HOLDING -- waits for rows; does not advance
constexpr int kScrollProbe = 1;
constexpr int kScrollSetBig = 2;
constexpr int kScrollReadBig = 12;
constexpr int kScrollHoldA = 13;  // HOLDING -- wall clock, so a 3 s capture poll lands
constexpr int kScrollSetZero = 14;
constexpr int kScrollMoveCur = 22;
constexpr int kScrollWheelPre = 32;
constexpr int kScrollNotch2 = 34;
constexpr int kScrollNotch3 = 36;
constexpr int kScrollNotch4 = 38;
constexpr int kScrollReadPost = 50;
constexpr int kScrollHoldB = 51;  // HOLDING -- wall clock

// Whether `step` is one of this file's: its phases and the idle ticks between them.
inline bool Owns(int step) { return step >= kScrollWait && step <= kScrollHoldB; }

// One tick of the phase `step`.
Move Run(int step, const Frame& f);

}  // namespace ui::server_browser_selftest::scroll

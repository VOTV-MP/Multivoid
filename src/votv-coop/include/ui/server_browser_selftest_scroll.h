// ui/server_browser_selftest_scroll.h -- the scroll phases of the browser's driven self-check (SCROLL CONTROL and the
// WHEEL VERDICT), split out of server_browser_selftest.cpp, which owns the phase counter and the clock.
// Game thread only.

#pragma once

#include "ui/server_browser_selftest_phase.h"

namespace ui::server_browser_selftest::scroll {

// Phase numbers of the phases this file runs; the schedule's other numbers follow in the ladder and the other phase
// files, one counter through them all.
constexpr int kScrollWait = 0;   // HOLDING -- waits for rows; does not advance
constexpr int kScrollProbe = 1;
constexpr int kScrollSetBig = 2;
constexpr int kScrollReadBig = 3;    // WAITING for the view to settle
constexpr int kScrollHoldA = 4;      // HOLDING -- wall clock, so a 3 s capture poll lands
constexpr int kScrollSetZero = 5;
constexpr int kScrollMoveCur = 6;
constexpr int kScrollWheelPre = 7;   // WAITING for the pointer and the list back at its top; posts the first notch
constexpr int kScrollNotch2 = 8;     // each WAITING for the notch before it to be read
constexpr int kScrollNotch3 = 9;
constexpr int kScrollNotch4 = 10;
constexpr int kScrollReadPost = 11;  // WAITING for the last notch to be read and the view to settle
constexpr int kScrollHoldB = 12;     // HOLDING -- wall clock

// Whether `step` is one of this file's.
inline bool Owns(int step) { return step >= kScrollWait && step <= kScrollHoldB; }

// One tick of the phase `step`.
Move Run(int step, const Frame& f);

}  // namespace ui::server_browser_selftest::scroll

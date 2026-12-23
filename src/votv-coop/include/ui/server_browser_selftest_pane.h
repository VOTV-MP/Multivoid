// ui/server_browser_selftest_pane.h -- the pane phase of the browser's driven self-check: PLAYERS (a made detail drawn into the
// Players section reads back as its rows, and hidden names as the hidden line) and MORE INFO (a posted click on the More info
// header opens that section and folds Players), and the two shots of the pane over a real picked row. Split out of
// server_browser_selftest.cpp, which owns the phase counter and the clock. Game thread only.

#pragma once

#include "ui/server_browser_selftest_phase.h"

namespace ui::server_browser_selftest::pane {

// Phase numbers: between the master tabs and the row phases.
constexpr int kFoldClick  = 42;
constexpr int kFoldVerify = 43;
constexpr int kFoldAfter  = 44;   // the first phase past this family: a FAIL jumps here, the ladder goes on

// The two looks of the pane with a real row picked, after the row phases (a pick made before them would let ROW SELECT pass on
// it): PLAYERS (the first unlocked row that shows its players, drawn, Players open), then MORE (More info open), each held
// for a capture.
constexpr int kShotPick     = 52;
constexpr int kShotPlayers  = 53;   // WAITING for the detail, then HOLDING
constexpr int kShotMore     = 54;   // HOLDING the first shot, then opens More info
constexpr int kShotMoreHold = 55;   // HOLDING -- wall clock
constexpr int kShotAfter    = 56;   // the first phase past this family: the Back click

inline bool Owns(int step) {
    return (step >= kFoldClick && step <= kFoldVerify) || (step >= kShotPick && step <= kShotMoreHold);
}

// One tick of the phase `step`.
Move Run(int step, const Frame& f);

}  // namespace ui::server_browser_selftest::pane

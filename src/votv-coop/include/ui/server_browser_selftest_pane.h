// ui/server_browser_selftest_pane.h -- the pane phase of the browser's driven self-check: MORE INFO (a real click on the More
// info header opens that section and folds Players). Split out of server_browser_selftest.cpp, which owns the phase counter, the
// clock and the cursor. Game thread only.

#pragma once

#include "ui/server_browser_selftest_phase.h"

namespace ui::server_browser_selftest::pane {

// Phase numbers: between the master tabs and the row phases.
constexpr int kFoldAim    = 167;
constexpr int kFoldDown   = 168;
constexpr int kFoldUp     = 169;
constexpr int kFoldVerify = 170;
constexpr int kFoldAfter  = 171;   // the first phase past this family: a FAIL jumps here, the ladder goes on

inline bool Owns(int step) { return step >= kFoldAim && step <= kFoldVerify; }

// One tick of the phase `step`.
Move Run(int step, const Frame& f);

// The red arm: the dev row `browser_pane_red` builds the pane's section headers deaf, so the click changes nothing and the
// verdict says FAIL. Latched on first call; false with the row off.
bool Red();

}  // namespace ui::server_browser_selftest::pane

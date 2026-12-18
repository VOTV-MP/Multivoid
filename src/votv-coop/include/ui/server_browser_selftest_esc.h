// ui/server_browser_selftest_esc.h -- the Escape phases of the browser's driven self-check (ESC SELFTEST: a real
// VK_ESCAPE held across ticks, read by the screen's release edge), split out of server_browser_selftest.cpp, which owns
// the phase counter, the clock and the cursor. Game thread only.

#pragma once

#include "ui/server_browser_selftest_phase.h"

namespace ui::server_browser_selftest::esc {

// Phase numbers of the phases this file runs.
constexpr int kEscPress = 76;
constexpr int kEscObserve = 79;
constexpr int kEscRelease = 82;

inline bool Owns(int step) { return step >= kEscPress && step <= kEscRelease; }

// One tick of the phase `step`.
Move Run(int step);

}  // namespace ui::server_browser_selftest::esc

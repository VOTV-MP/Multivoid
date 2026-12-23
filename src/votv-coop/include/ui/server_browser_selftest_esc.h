// ui/server_browser_selftest_esc.h -- the Escape phases of the browser's driven self-check (ESC SELFTEST: a posted
// VK_ESCAPE held until the window reads it, closed by the screen's release edge), split out of
// server_browser_selftest.cpp, which owns the phase counter and the clock. Game thread only.

#pragma once

#include "ui/server_browser_selftest_phase.h"

namespace ui::server_browser_selftest::esc {

// Phase numbers of the phases this file runs.
constexpr int kEscPress = 17;
constexpr int kEscObserve = 18;   // the press is seen, the release posted
constexpr int kEscClosed = 19;    // the release is taken

inline bool Owns(int step) { return step >= kEscPress && step <= kEscClosed; }

// One tick of the phase `step`.
Move Run(int step, const Frame& f);

}  // namespace ui::server_browser_selftest::esc

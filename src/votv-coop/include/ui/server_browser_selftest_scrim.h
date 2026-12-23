// ui/server_browser_selftest_scrim.h -- the scrim phases of the browser's driven self-check (SCRIM SELFTEST), split out
// of server_browser_selftest.cpp, which owns the phase counter and the clock. Game thread only.

#pragma once

#include "ui/server_browser_selftest_phase.h"

namespace ui::server_browser_selftest::scrim {

// Phase numbers of the phases this file runs.
constexpr int kScrimMoveOut = 13;
constexpr int kScrimSampleOut = 14;
constexpr int kScrimMoveIn = 15;
constexpr int kScrimSampleIn = 16;

inline bool Owns(int step) { return step >= kScrimMoveOut && step <= kScrimSampleIn; }

// One tick of the phase `step`.
Move Run(int step, const Frame& f);

}  // namespace ui::server_browser_selftest::scrim

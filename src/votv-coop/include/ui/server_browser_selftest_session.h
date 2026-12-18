// ui/server_browser_selftest_session.h -- the hosting phases of the browser's driven self-check (SESSION, VERSION
// WARNING, SESSION MASTER, LOCK and SESSION BACK: the hosting window's Next, step two and its Back), split out of
// server_browser_selftest.cpp, which owns the phase counter, the clock and the cursor. Game thread only.

#pragma once

#include "ui/server_browser_selftest_phase.h"

namespace ui::server_browser_selftest::session {

// Phase numbers of the phases this file runs.
constexpr int kSessOpen = 391;
constexpr int kSessNextMove = 399;
constexpr int kSessNextDown = 405;
constexpr int kSessNextUp = 409;
constexpr int kSessVerify = 417;
constexpr int kSessShotHold = 418;
constexpr int kSessWarnHold = 419;   // the version warning, held for the eye; then Next again
constexpr int kSessLockMove = 425;
constexpr int kSessLockDown = 431;
constexpr int kSessLockUp = 435;
constexpr int kSessLockVerify = 443;
constexpr int kSessLockHold = 444;
constexpr int kSessBackMove = 451;
constexpr int kSessBackDown = 457;
constexpr int kSessBackUp = 461;
constexpr int kSessBackVerify = 469;

inline bool Owns(int step) { return step >= kSessOpen && step <= kSessBackVerify; }

// Forget the previous run's version-warning sighting; the ladder calls it when it arms.
void Reset();

// One tick of the phase `step`.
Move Run(int step, const Frame& f);

}  // namespace ui::server_browser_selftest::session

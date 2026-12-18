// ui/server_browser_selftest_include.h -- the last phases of the browser's driven self-check: INCLUDE (a real click on an include
// box shows or leaves out its class of servers, a second click restores them) and DOUBLE CLICK JOIN (two quick presses on a full
// server's row pick it and reach the join path with its lobby id). They run after the hosting phases, on a browser the first
// phase re-opens. Split out of server_browser_selftest.cpp, which owns the phase counter, the clock and the cursor. Game thread
// only.

#pragma once

#include "ui/server_browser_selftest_phase.h"

namespace ui::server_browser_selftest::include {

constexpr int kReopen      = 500;
constexpr int kBoxAim1     = 501;
constexpr int kBoxDown1    = 502;
constexpr int kBoxUp1      = 503;
constexpr int kBoxVerify1  = 504;
constexpr int kBoxAim2     = 505;
constexpr int kBoxDown2    = 506;
constexpr int kBoxUp2      = 507;
constexpr int kBoxVerify2  = 508;
constexpr int kDblFind     = 509;
constexpr int kDblAim     = 510;
constexpr int kDblDown1    = 511;
constexpr int kDblUp1      = 512;
constexpr int kDblDown2    = 513;
constexpr int kDblUp2      = 514;
constexpr int kDblVerify   = 515;

inline bool Owns(int step) { return step >= kReopen && step <= kDblVerify; }

// One tick of the phase `step`.
Move Run(int step, const Frame& f);

// The red arms, each latched on first call and false with its row off: `browser_include_red` builds the include boxes deaf to the
// pointer's press, so the INCLUDE click changes nothing; `browser_dblclick_red` makes the list drop the double-click
// join alone, so a row still picks and only DOUBLE CLICK JOIN says FAIL.
bool RedBoxes();
bool RedRows();

}  // namespace ui::server_browser_selftest::include

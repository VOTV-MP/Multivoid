// ui/server_browser_selftest_include.h -- the last phases of the browser's driven self-check: INCLUDE (the cheats box asked what it
// leaves out; a posted click on an include box shows or leaves out its class of servers, a second click restores them) and DOUBLE CLICK JOIN (two quick posted clicks on a
// full server's row pick it and reach the join path with its lobby id). They run after the input phases, on a browser the first
// phase re-opens. Split out of server_browser_selftest.cpp, which owns the phase counter and the clock. Game thread only.

#pragma once

#include "ui/server_browser_selftest_phase.h"

namespace ui::server_browser_selftest::include {

constexpr int kReopen      = 67;   // WAITING for the browser and its boxes on show
constexpr int kBoxClick1   = 68;
constexpr int kBoxVerify1  = 69;
constexpr int kBoxClick2   = 70;
constexpr int kBoxVerify2  = 71;
constexpr int kDblFind     = 72;
constexpr int kDblLaid     = 73;   // WAITING for the scrolled-to row to be laid out
constexpr int kDblClick1   = 74;
constexpr int kDblClick2   = 75;
constexpr int kDblVerify   = 76;

inline bool Owns(int step) { return step >= kReopen && step <= kDblVerify; }

// One tick of the phase `step`.
Move Run(int step, const Frame& f);

}  // namespace ui::server_browser_selftest::include

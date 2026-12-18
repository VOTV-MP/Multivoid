// ui/server_browser_selftest_input.h -- the input-window phases of the browser's driven self-check (INPUT DIRECT, INPUT
// TYPE and INPUT NAME: the direct-connect and change-name windows, typed into with real window messages), split out of
// server_browser_selftest.cpp, which owns the phase counter, the clock and the cursor. Game thread only.

#pragma once

#include "ui/server_browser_selftest_phase.h"

namespace ui::server_browser_selftest::input {

// Phase numbers of the phases this file runs.
// The two input windows, last because they are the only phases that leave a window other than
// the browser on screen; each asserts that it opens (the browser itself has no text entry) and
// holds long enough to be photographed.
constexpr int kInputDirectShot = 354;
constexpr int kInputDirectHold = 355;
// The typing is preceded by a click on the address box, as a player focuses it: the field's own
// focus is not assumed, since a stale Escape release from the hosting phases blurs it.
constexpr int kInputClickMove = 356;   // kInputDirectHold + 1, since the counter advances by one after a break
constexpr int kInputClickDown = 362;
constexpr int kInputClickUp = 366;
constexpr int kInputFocusVerify = 370;
constexpr int kInputTypePost = 371;
constexpr int kInputTypeCharsVerify = 372;
constexpr int kInputTypeBackPost = 373;
constexpr int kInputTypeVerify = 374;
constexpr int kInputNameOpen = 377;
constexpr int kInputNameShot = 383;
constexpr int kInputNameHold = 384;

inline bool Owns(int step) { return step >= kInputDirectShot && step <= kInputNameHold; }

// One tick of the phase `step`.
Move Run(int step, const Frame& f);

}  // namespace ui::server_browser_selftest::input

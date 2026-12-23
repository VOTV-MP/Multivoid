// ui/server_browser_selftest_input.h -- the input-window phases of the browser's driven self-check (INPUT DIRECT, INPUT
// TYPE: the Join by IP window, typed into with posted window messages), split out of
// server_browser_selftest.cpp, which owns the phase counter and the clock. Game thread only.

#pragma once

#include "ui/server_browser_selftest_phase.h"

namespace ui::server_browser_selftest::input {

// Phase numbers of the phases this file runs.
// The input window, here because it is the only phase that leaves a window other than
// the browser on screen; it asserts that it opens (the browser itself has no text entry) and
// holds long enough to be photographed.
constexpr int kInputDirectShot = 59;
constexpr int kInputDirectHold = 60;
// The typing is preceded by a click on the address box, as a player focuses it: the field's own
// focus is not assumed.
constexpr int kInputClickBox = 61;
constexpr int kInputFocusVerify = 62;
constexpr int kInputTypePost = 63;
constexpr int kInputTypeCharsVerify = 64;
constexpr int kInputTypeBackPost = 65;
constexpr int kInputTypeVerify = 66;

inline bool Owns(int step) { return step >= kInputDirectShot && step <= kInputTypeVerify; }

// One tick of the phase `step`.
Move Run(int step, const Frame& f);

}  // namespace ui::server_browser_selftest::input

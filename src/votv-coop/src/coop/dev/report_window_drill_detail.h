// coop/dev/report_window_drill_detail.h -- what report_window_drill.cpp (the arm, the waits and the posted inputs) shares
// with report_window_drill_steps.cpp (the steps). Private to the drill.

#pragma once

#include "coop/session/rig_verdict.h"

#include <cstdint>
#include <functional>

namespace coop::dev::report_window_drill::detail {

// Every wait of the drill ends INVALID at its bound, naming what it waited for; a verdict is never decided by a bound.
inline constexpr uint64_t kBoundMs = 90000;

// Runs `f` on the game thread and returns what it answered.
bool Q(const std::function<bool()>& f);

// Two round trips: whatever the game thread was posted before this call has run when it returns.
void Drain();

// The step under way, which every verdict and wait names.
void Step(int number, const char* name);

// One verdict line for the step under way, printf-style; false so a step can `return Say(...)`.
bool Say(coop::rig_verdict::Outcome outcome, const char* fmt, ...);

// Waits until `cond` (asked on the game thread) holds; INVALID, said, on a shutdown or the bound.
bool WaitUntil(const char* what, const std::function<bool()>& cond);

// An Escape or Enter posted to the game window. True once the window has seen it, its release has left the queue and the
// game thread has run what it posted.
bool PostKey(unsigned vk);

// The characters of `text` posted to the game window. True once none is left in the queue and the game thread has run on.
bool PostText(const wchar_t* text);

// A posted click on the widget `widgetOf` names, the way a hand presses it. True once the click was handled to its end; the
// caller judges its effect.
bool Click(const std::function<void*()>& widgetOf, const char* what);

// The steps: all eight, or with `picture` the first two and the hold for the photograph. True when every check held; else
// the verdict is said.
bool Steps(bool picture);

}  // namespace coop::dev::report_window_drill::detail

// ui/pane_state.h -- the state of a pane that has nothing to show: still loading, nothing there, or a
// read that failed.
//
// Each says WHAT is the case and, when there is something to do, WHAT TO DO NEXT, in two plain
// sentences. A failed read is therefore never drawn as a normal page, and a page that is only still
// loading is never worded as a failure.

#pragma once

#include <cstdint>

namespace ui::pane_state {

// Loading: the data is on its way; no colour. Empty: there is none, and that is the truth; no colour.
// Error: the read failed; the first sentence is drawn in the error colour.
enum class PaneKind : uint8_t { Loading, Empty, Error };

// Draw the state at the cursor, wrapped to the pane. `what` is the translated first sentence; `next` is
// the translated advice, or null when there is none. Render thread, inside a frame.
void PaneState(PaneKind kind, const char* what, const char* next);

}  // namespace ui::pane_state

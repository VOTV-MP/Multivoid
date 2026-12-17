// coop/dev/native_text_probe.h -- WHICH WAY OF FOCUSING A NATIVE UMG FIELD LETS IT TAKE TYPED TEXT?
//
// A ladder of seven rungs run in three passes of three orders (the rung table is in the .cpp), each a
// FRESH UEditableTextBox on the live native browser panel, focused one way (same tick, after layout,
// SetUserFocus, SetInputMode_UIOnlyEx, key-down, user focus in the same tick, no focus at all), fed
// posted keys and removed. It ends on `[native_text_probe] VERDICT ladder: pass R0=.. R1=.. | pass ..`
// and the rig's `rig: VERDICT native_text_probe PASS|INVALID -- ladder: ..`.
// The first rung is the control: the earlier same-tick recipe, which read EMPTY.
//
// It asserts on the TEXT and not on a focus flag: HasKeyboardFocus() reads false on a live
// on-screen field (UMG tests the cached SObjectWidget wrapper), so the focus accessors are logged
// beside each rung as advisory reads only. No mouse is moved. DEV-ONLY, and it WRITES: it adds
// fields to the live panel and posts characters into the game window, behind its own config row.

#pragma once

namespace coop::dev::native_text_probe {

// Called once per native-browser tick, with the browser's own content panel. Does
// nothing unless `native_text_probe` is `ladder` or `look`. `ladder` runs its whole
// ladder ONCE per process and then latches: the verdict is a property of the build, not
// of the frame. `look` hands the panel to coop/dev/native_text_look.
//
// `panel` may be null (the screen is not built yet) -- the probe simply waits. The browser must be
// shown for a box to be laid out; a box that never reports a size ends its rung INVALID.
void Tick(void* panel);

}  // namespace coop::dev::native_text_probe

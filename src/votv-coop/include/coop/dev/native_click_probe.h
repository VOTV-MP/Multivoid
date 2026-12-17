// coop/dev/native_click_probe.h -- DOES SLATE'S OWN CLICK ROUTING SEE A POSTED CLICK ON A WIDGET OF OURS?
//
// Three arms, each on a fresh widget added to the native browser's column and removed after:
//   bound    a UButton whose OnPressed, OnReleased and OnClicked are each bound to (the button, a native function the game
//            never dispatches) with an interceptor on each function, clicked five times by posted mouse messages: the
//            three interceptor counts are the reading (a click Slate completes reads 5/5/5).
//   unbound  the same button and clicks with no bind (the red): the three counts must be 0/0/0.
//   box_click a UEditableTextBox clicked once, then 'MV' posted as characters with NO focus call: its Text is the
//            reading (TOOK means the click focused it).
// The pointer is held by ui/native_pointer and moved by coop/dev/posted_click; the OS cursor is never touched.
// DEV-ONLY and it WRITES: widgets are added to the live window and messages are posted into the game window, behind its
// own config row. Ends on `rig: VERDICT native_click_probe PASS|INVALID -- bound(pressed/released/clicked)=<p>/<r>/<c>
// of 5 unbound=<p>/<r>/<c> of 5 box_click=<..>`.

#pragma once

namespace coop::dev::native_click_probe {

// Called once per native-browser tick with a panel of the browser's window that no other code walks by index: never the
// rows' list, whose every child the rows code reads as a lobby row (null while the screen is not built; the probe
// waits). Does nothing unless `native_click_probe=1`. Runs its arms once per process and latches. Game thread.
void Tick(void* panel);

}  // namespace coop::dev::native_click_probe

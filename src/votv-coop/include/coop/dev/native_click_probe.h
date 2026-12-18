// coop/dev/native_click_probe.h -- DOES SLATE'S OWN CLICK ROUTING SEE A POSTED CLICK ON A WIDGET OF OURS?
// Seven arms, each on a fresh widget added to the native browser's column and removed after:
//   bound    a UButton whose OnPressed, OnReleased and OnClicked are each bound to (the button, a native function the game
//            never dispatches) with an interceptor on each function, clicked five times by posted mouse messages: the
//            three interceptor counts are the reading (a click Slate completes reads 5/5/5).
//   unbound  the same button and clicks with no bind (the red): the three counts must be 0/0/0.
//   box_click a UEditableTextBox clicked once, then 'MV' posted as characters with NO focus call: TOOK when its Text
//            holds them.
//   box_events, box_escape  a box typed into, then sent Enter / Escape, its OnTextChanged and OnTextCommitted bound as
//            the button's are: the text and commit method are read from the delegates' parameters (one ARM line).
//   hover    a button's OnHovered and OnUnhovered through widget_click, the pointer moved onto it and off five times.
//   aim      (coop/dev/native_click_probe_aim.h, run once, last) a 16x16 button moved over nine places of the window, clicked
//            at three client points each: the drills' own aim, and two computed from the viewport.
// The pointer is held by ui/native_pointer and moved by coop/dev/posted_click; the OS cursor is never touched. DEV-ONLY,
// and it WRITES (widgets added to the live window, messages posted into it), behind its own config row. Ends on
// `rig: VERDICT native_click_probe PASS|INVALID -- bound(pressed/released/clicked)=<p>/<r>/<c> of 5 unbound=<..>
// box_click=<..> box_events=<..> hover(hovered/unhovered)=<h>/<u> of 5 drill_cursor=<..> aim(current/B/C)=<n>/<n>/<n> of 9`.

#pragma once

namespace coop::dev::native_click_probe {

// Called once per native-browser tick with a panel of the browser's window that no other code walks by index: never the
// rows' list, whose every child the rows code reads as a lobby row (null while the screen is not built; the probe
// waits). Does nothing unless `native_click_probe=1`. Runs its arms once per process and latches. Game thread.
void Tick(void* panel);

}  // namespace coop::dev::native_click_probe

// coop/dev/object_labels_drill.h -- [dev] DO THE OBJECT LABELS STAND AT THEIR OBJECTS AND SAY WHAT THEY ARE?
//
// A host alone, `object_labels_drill` on or red (env VOTVCOOP_OBJECT_LABELS_DRILL), cheats on, `devkeys`, `drill_cursor`. The
// drill turns the labels on through their rows at a 100 m radius, reads their widgets back and puts the rows back.
//   1. the totals line and a label stand; the nearest label says its class and net identity within 24 px of its object;
//   2. the net row off: that label's second line is collapsed and the first still stands; on: the line is back;
//   3. the Tools window's On check (Developer tab) pressed: the row reads off and no label stands; pressed again: back;
//   4. the window closed: the cursor bit reads as before it opened and the view turns on the controller's own look input
//      (not the hand's mouse: a drill moves no real pointer).
// The labels' cost is logged, a picture object-labels.png is taken, and the verdict is PASS.
//
// `rig: VERDICT object_labels PASS|FAIL|INVALID`. A wrong widget is FAIL the first time it is read, a few presented frames
// after the change, and step 4's view after 10 presented frames unmoved; every time bound, and nothing to label in view,
// is INVALID. `red`: the view leaves every label at the screen's corner, so step 1's place check must FAIL.

#pragma once

namespace coop::dev::object_labels_drill {

// Listens for the `rig: READY hosting` line when the row arms the drill. Boot, game thread.
void Install();

// Once per game-thread pump tick, after ui::object_labels::Tick. A no-op unless armed, and once done.
void Tick();

}  // namespace coop::dev::object_labels_drill

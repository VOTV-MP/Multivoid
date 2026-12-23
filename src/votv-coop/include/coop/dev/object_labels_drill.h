// coop/dev/object_labels_drill.h -- [dev] DO THE OBJECT LABELS STAND AT THEIR OBJECTS AND SAY WHAT THEY ARE?
//
// A host alone, `object_labels_drill` on or red (env VOTVCOOP_OBJECT_LABELS_DRILL), with `devkeys` and `drill_cursor`. The
// drill turns the labels on through their rows at a 100 m radius and reads ui/object_labels' widgets back from the
// engine; it puts the rows back at its end.
//   1. the totals line and a label stand; the nearest label says its object's class and net identity and its box is within
//      24 px of that object's projection;
//   2. the net row off: that label's second line is collapsed and the first still stands; on: the line is back;
//   3. the Tools window's On check (Myself) pressed: the row reads off and no label stands; pressed again: they are back.
// What the labels cost a tick is logged, a picture object-labels.png is taken, and the verdict is PASS.
//
// The verdict is `rig: VERDICT object_labels PASS|FAIL|INVALID`. A wrong widget is FAIL the first time it is read, which is
// a few presented frames after the change reached the widgets; every time bound, and nothing to label in view, is INVALID.
// `red`: the view leaves every label at the screen's corner, so step 1's place check must FAIL.

#pragma once

namespace coop::dev::object_labels_drill {

// Listens for the `rig: READY hosting` line when the row arms the drill. Boot, game thread.
void Install();

// Once per game-thread pump tick, after ui::object_labels::Tick. A no-op unless armed, and once done.
void Tick();

}  // namespace coop::dev::object_labels_drill

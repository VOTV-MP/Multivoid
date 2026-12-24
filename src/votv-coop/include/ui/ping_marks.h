// ui/ping_marks.h -- a ping as the player sees it, in the game's own UMG: for each player's live mark, three ripples, a dot
// and the distance at the marked spot, or an arrow at the screen's edge toward a spot out of view.
//
// coop::ping holds and projects the marks; this module draws them. One UserWidget per player, built at that player's first
// mark, collapsed between marks and dropped with the world it was built in. GAME THREAD only.

#pragma once

namespace ui::ping_marks {

// Brings the widgets to the marks coop::ping::Update just projected. Called from the frame tail right after the other views.
void Tick();

// A frame without a tick, after coop::ping::ProjectMarks: each mark that is built and shown is moved to its point or to
// the edge toward it, and an arrow is turned. The ripples become an arrow, or back, at the next Tick.
void Place();

// [dev] What the drill reads of `slot`'s widget: its root, or null when none is built, and whether it shows an arrow rather
// than the ripples. False when the widget is not shown.
bool ShownFor(int slot, void*& outRoot, bool& outArrow);

}  // namespace ui::ping_marks

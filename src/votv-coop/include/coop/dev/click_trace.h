// coop/dev/click_trace.h -- [dev] what happened to a drill's posted click between its button-down and its button-up.
//
// A button completes a click at the release only while it is hovered and still holds the mouse it took at the press. Two
// drills lost a click that way: the button read pressed, the release was handled, and its OnClicked never ran, with nothing in
// the log to tell it from a button that does nothing. This keeps, for the last click posted: the target's hover, press and
// mouse capture when the press was seen to land and again at the very message that carries the release, before the game
// handles it; every window message in between that a drill did not post and that can take the mouse away; which window was in
// front, where the hand's cursor stood and when a person last touched the PC.
// Written by coop/dev/posted_click, which answers the drills from it. Game thread, which is the window procedure's.

#pragma once

namespace coop::dev::click_trace {

// A button-down is about to be posted on `widget` (null for a point in no widget): the last trace goes, this one starts.
void Begin(void* widget);

// The target was seen to read pressed.
void Landed();

// Why the click says nothing about its target: it was gone at the release AND something from outside the game took it (another
// window in front of the game's at the landing, or a message in between). Null
// otherwise, and a missing effect is then the drill's own FAIL: the target held the click to the end, or it lost it with nothing
// from outside seen, as when the mod's own repaint moves a row away under the pointer, which a player would lose too. The trace
// goes to the log in one line, once per click: always when `effectMissing`, else only when the click was gone. The readings alone
// are logged for every click, at its release: a lost one is told from a good one only beside it.
const char* Tell(bool effectMissing);

}  // namespace coop::dev::click_trace

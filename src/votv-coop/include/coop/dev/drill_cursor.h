// coop/dev/drill_cursor.h -- [dev] THE CURSOR SLATE READS IS THE DRILL'S HELD POINTER.
//
// A drill presses a control with posted mouse messages and never moves the OS cursor, so Slate's hover, which it takes from
// the OS (FWindowsCursor::GetPosition -> user32!GetCursorPos), stays where the hand left it. A button completes a click only
// while hovered at the release: the posted press and release reached OnPressed and OnReleased and OnClicked never fired.
// This detours GetCursorPos so that, while ui/native_pointer holds a drill's point, the engine is told that point (client
// pixels turned to screen pixels on the game window); otherwise the OS answers. WindowFromPoint is answered the same way at that
// point, so a window of the person's that lies over the game does not take the hover. SetCursorPos is never called and the real
// cursor never moves. Behind its own config row (`drill_cursor`, default off). Nothing in ui/ knows this exists.

#pragma once

namespace coop::dev::drill_cursor {

// Installs the detour once per process when `drill_cursor=1`; idempotent and latched, a failed install is not retried.
// Game thread. Called at boot (harness), so no drill pays for it in a session; a later call finds it in place.
void EnsureInstalled();

// Whether the detour is in place: a verdict that depends on the game seeing the held point says which it had.
bool Installed();

// Where the OS cursor stands, in screen pixels, past the detour: the hand's, never the held point. False with no reading.
bool RealPosition(long& x, long& y);

}  // namespace coop::dev::drill_cursor

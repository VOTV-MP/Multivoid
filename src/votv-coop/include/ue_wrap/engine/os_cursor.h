// ue_wrap/engine/os_cursor.h -- the operating system's mouse cursor, read and moved in desktop pixels: the space
// umg::WidgetScreenRect reports a widget in (the client origin included), which the engine's own cursor converter
// (umg::CursorToWidgetAbsolute) takes back from. That agreement is measured with the game's window away from the desktop's origin
// and its UI unscaled; at another UI scale or a scaled desktop it is not measured. Slate reads the OS cursor every frame and
// hovers what is under it, so moving the cursor onto a widget is how a caller points at it as a hand does. Engine-wrapper layer
// (principle 7): no gameplay, network or coop state. Game thread.

#pragma once

namespace ue_wrap::os_cursor {

// The cursor in desktop pixels, as the OS holds it (CURSORINFO, so a test pointer that answers GetCursorPos instead is not
// read). False with no reading.
bool Position(long& x, long& y);

enum class Move : unsigned char {
    Moved,          // the cursor was set and reading it back gave the point (within the slack MoveTo names)
    NotForeground,  // the game's window was not given or is not the foreground window: nothing was moved
    OutsideWindow,  // the point is not inside the game window's client area: nothing was moved
    Refused,        // the OS or a hook did not take the move (the read-back differs), or the window could not be read
};

// Moves the cursor to the desktop pixel (x, y) when `gameWindow` (an HWND, the game's own viewport window the caller holds) is the
// foreground window and the point lies inside its client area. The one place the mod writes the cursor for a caller that is not
// the game's own mouselook. The write goes through the process's SetCursorPos, so the overlay's hook counts it among the game's
// own cursor writes. The read-back accepts a cursor within 2 px of the point on each axis: a scaled desktop rounds the point on
// the way in and out, while a clamp by ClipCursor or a swallowed write misses by far more.
Move MoveTo(void* gameWindow, long x, long y);

}  // namespace ue_wrap::os_cursor

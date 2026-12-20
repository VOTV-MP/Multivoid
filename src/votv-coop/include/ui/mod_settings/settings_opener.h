// ui/mod_settings/settings_opener.h -- a coop screen sends the player to the game's own Settings, at one of the mod's rows.
//
// The screen does not draw a Settings of its own and sets no page: the opener presses the main menu's Settings button through its
// bound event, as the player's click does, so the game starts its settings screen and ui/mod_settings adds the mod's sections to
// it. When those stand, the opener opens the row's area if it was folded and brings the row to the middle of the view at once (no
// animation). On the frame tail on which the row's painted rect reads the same as on the tail before, it moves the mouse cursor onto
// the row, so Slate hovers it as it does for a hand: the label turns yellow and the description panel reads its description (the
// game's settings controls take no keyboard focus), and the player's next move unhovers it. The move is bounded: it is the direct
// effect of the player's own click on Open Settings and happens once for it; only while the game's window (the one the input filter
// holds) is in front; only to a point inside that window and inside the visible settings view (a row just in view is left so, said
// once); not when the player has moved the mouse since the click; and not once the settings screen is no longer the page on show.
// The screen the player left is told to open again when Settings is left, by its own Back or by the key that leaves it
// (Escape). The screens reach this through ui/settings_door, which Install fills.
// Main menu only: refused, said, when the menu that holds the pages is the pause menu or is not there. Game thread only.

#pragma once

#include "ui/mod_settings/mod_settings.h"

namespace ui::mod_settings::settings_opener {

// Registers the opener with the sections' watch and fills ui/settings_door. Once, at boot (the harness calls it).
void Install();

// The opener's frame-tail step: the one cursor move of a request, when the row's painted rect has settled. A bool read while no
// request is waiting. The pump's frame tail calls it.
void OnFrameTail();

// Dev red arm: the scroll to the row is not requested, so the drill can show the row left out of view.
void DevSkipScroll(bool on);
// Dev red arm: the cursor move is not made once every bound has passed, so the drill can show the hover it checks does not come
// from anything else.
void DevSkipMove(bool on);

// How an open ended, for the drill.
enum class Pointing : unsigned char {
    Rests,          // the cursor was moved onto the row and read back there
    NoRow,          // the sections had no scroll box or no control for the row: nothing was shown
    NotForeground,  // the game window is not in front: the cursor was left
    OutOfView,      // the row's centre is not inside the visible settings view: the cursor was left
    MouseMoved,     // the player moved the mouse since the click: the cursor was left
    Refused,        // the cursor could not be read or the OS did not take the move
    Left,           // the settings screen was left (or its sections gone) before the row was settled
};
using OpenedFn = void (*)(Pointing);

// Dev: `fn` is told once per open, when the open has ended: after the cursor move, or with the reason there was none.
void DevOnOpened(OpenedFn fn);

}  // namespace ui::mod_settings::settings_opener

// coop/dev/posted_click.h -- [dev] a click on a native screen by posted window messages, for the menu drills.
//
// The OS cursor belongs to the person at the machine, so a drill presses a control with WM_MOUSEMOVE, WM_LBUTTONDOWN and
// WM_LBUTTONUP posted to the game window in client pixels, with ui/native_pointer holding the pointer for them: the
// screens' own hit tests then decide as for a hand, and no foreground window is needed. A widget's centre in widget space
// is not client pixels at every UI scale, so a move is corrected by what the screens' own conversion reads back until the
// pointer is on the target. One owner of that loop for every drill that clicks (browser_filter_drill, host_window_drill).
// Game thread only.

#pragma once

#include <cstdint>

namespace coop::dev::posted_click {

// One drill's pointer: the client pixel last posted, and whether a move to it was posted and not yet read back.
struct Aim {
    long     x = 0, y = 0;
    bool     posted = false;
    bool     upGone = false;   // ClickHandled: the posted button-up has been seen to leave the window's queue
    uint64_t drain = 0;        // ...and the game thread's drain count at that moment
    bool     downGone = false; // PressHandled: the posted button-down has been seen to leave the window's queue
    uint64_t downDrain = 0;    // ...and the game thread's drain count at that moment
};

enum class Aimed {
    Wait,        // not on the target yet (not laid out, not delivered, or a correction was just posted): ask again next tick
    On,          // the pointer is on the target, as the screens' own hit test reads it
    NoWindow,    // the game window was not found to post to
};

// Takes the pointer from the OS if the drill does not hold it, and walks it onto `widget` (its rect's centre).
Aimed AimAtWidget(Aim& aim, void* widget);

// The same onto a point in widget space, to within two pixels: a target that is no widget (one row above a list).
Aimed AimAtPoint(Aim& aim, float widgetX, float widgetY);

// The next aim starts again from a first guess.
void Forget(Aim& aim);

// A move of the held pointer to client pixel (x, y).
bool Move(Aim& aim, long x, long y);

// The button at the aim's pixel. The release goes a tick after the press: the caller keeps its own posted-down state,
// and the window's messages arrive in order.
bool PostDown(const Aim& aim);
bool PostUp(const Aim& aim);

// Asked every tick after PostUp: true once the click has been handled to its end. Slate completes a click, and calls the
// delegates of the button it landed on, inside the message that carries the button-up, so once that message has left the
// game window's queue and a game-thread drain has begun since, an effect the click was to have has happened and one that
// has not never will. The caller judges the effect first and asks this only when it is missing: a FAIL decided on it is
// said at that moment, not at a bound. Reset by Forget.
bool ClickHandled(Aim& aim);

// The same for the button-down alone, asked every tick after PostDown: true once the press has been handled to its end, so an
// effect the press was to have (a drag begun) that is missing now never will be. Reset by Forget.
bool PressHandled(Aim& aim);

}  // namespace coop::dev::posted_click

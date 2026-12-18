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
    bool     haveRect = false; // the widget's screen rect as the last AimAtWidget call read it
    float    rectX = 0.f, rectY = 0.f, rectW = 0.f, rectH = 0.f;
    long     clientW = 0, clientH = 0;   // the game window's client size as the last AimAtWidget call read it
    bool     loggedOn = false;           // the On this aim reached has been logged
    int      grid = 0;                   // the point of the rect's grid the pointer is aimed at (0 = the centre)
    int      hoverTicks = 0;             // ticks the pointer has stood on that point reading the target unhovered
};

enum class Aimed {
    Wait,        // not on the target yet (not laid out, not delivered, or a correction was just posted): ask again next tick
    On,          // the pointer is on the target, as the screens' own hit test reads it
    NoWindow,    // the game window was not found to post to
    Covered,     // every point of the grid was tried and Slate read the target unhovered at each: another widget covers it
};

// The text a drill ends INVALID with on Covered.
inline constexpr const char* kCoveredText = "the target is covered by another widget at every point tried";

// Takes the pointer from the OS if the drill does not hold it, and walks it onto `widget` (its rect's centre). On only
// when the rect equals, within half a pixel, the one the previous call read: a screen still sliding or scaling into place
// (an open animation) has not settled, and a pointer aimed at its rect now misses the button it settles on. The window must
// have settled too: its client rect the same as the previous call read, and the viewport size Slate lays out at equal to
// it within a pixel (a game that starts at its saved resolution and is then moved to the rig's size lays the screen out
// twice); a viewport size that cannot be read is not settled. A call whose rect moved walks toward the new centre. The
// first On of an aim logs the client size and the point.
// On also needs Slate to read the target hovered (UWidget::IsHovered): a widget drawn above part of it, such as a window
// frame, takes the hover from the centre. The pointer then walks a fixed grid in the rect (the centre, the centres of the
// lower, upper, left and right thirds, the four quarter-corners), two ticks at each point for Slate to update the hover,
// and Covered says none of the nine was hovered. A hover that cannot be read leaves the old rule (no hover check).
Aimed AimAtWidget(Aim& aim, void* widget);

// The same onto a point in widget space, to within two pixels: a target that is no widget (one row above a list).
Aimed AimAtPoint(Aim& aim, float widgetX, float widgetY);

// The next aim starts again from a first guess.
void Forget(Aim& aim);

// A move of the held pointer to client pixel (x, y).
bool Move(Aim& aim, long x, long y);

// True while `widget`'s rect and the window's client size are still the ones the aim settled on and the target still reads
// hovered; when either moved or the hover went this logs it and forgets them, so the next AimAtWidget settles again.
bool StillOn(Aim& aim, void* widget);

enum class Pressed {
    Sent,        // the button-down was posted
    NoWindow,    // the game window was not found to post to
    Moved,       // the widget's rect moved since the aim settled: nothing was posted, the caller aims again
};

// The button at the aim's pixel; `widget` is the one just aimed at (null after AimAtPoint, which keeps no rect), checked
// with StillOn so a press never lands on a stale point. The release goes a tick after the press: the caller keeps its own
// posted-down state, and the window's messages arrive in order.
Pressed PostDown(Aim& aim, void* widget);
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

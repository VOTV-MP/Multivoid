// coop/dev/posted_click.h -- [dev] a click on a native screen by posted window messages, for the menu drills.
//
// The OS cursor belongs to the person at the machine, so a drill presses a control with WM_MOUSEMOVE, WM_LBUTTONDOWN and
// WM_LBUTTONUP posted to the game window in client pixels, with ui/native_pointer holding the pointer for them: the
// screens' own hit tests then decide as for a hand, and no foreground window is needed: with another window in front the game
// is told it is the active application from the press to the release (WM_ACTIVATEAPP to its own window), and past the release
// of a click that opens a combo's list, to the end of the next click. A widget's centre in widget space is not client pixels at
// every UI scale, so a move is corrected by what the screens' own conversion reads back until the pointer is on the target.
// One owner of that loop for every drill that clicks.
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
    bool     haveRect = false; // the widget's screen rect as the last AimAtWidget call read it
    float    rectX = 0.f, rectY = 0.f, rectW = 0.f, rectH = 0.f;
    long     clientW = 0, clientH = 0;   // the game window's client size as the last AimAtWidget call read it
    bool     loggedOn = false;           // the On this aim reached has been logged
    int      grid = 0;                   // the point of the rect's grid the pointer is aimed at (0 = the centre)
    int      hoverTicks = 0;             // ticks the pointer has stood on that point reading the target unhovered
    int      pressTicks = 0;             // AwaitPress: ticks since the last PostDown that the button has read unpressed
    bool     opensList = false;          // the pressed widget is a combo, whose click opens a list
    int      pressAttempts = 0;          // AwaitPress: presses of this button that did not register (not cleared by Forget)
    // The dev instrument (see AimAtWidget): what the aim said once about a cover and about a wait past 2 s.
    bool     loggedCover = false;
    bool     loggedWait = false;
    uint64_t waitSince = 0;      // GetTickCount64 at the first Wait of the current run of Waits; 0 = not waiting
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
// [dev] instrument: on Covered the widgets that read hovered are logged once (class, name, visibility, rect) with the target's own
// visibility, hover and rect; a run of Waits past 2 s logs its reason once (rect under 1 px, rect unsettled, viewport
// mismatch, pointer not arrived). Both lines are instruments: they decide nothing.
Aimed AimAtWidget(Aim& aim, void* widget);

// The same onto a point in widget space, to within two pixels: a target that is no widget (one row above a list).
Aimed AimAtPoint(Aim& aim, float widgetX, float widgetY);

// The next aim starts again from a first guess.
void Forget(Aim& aim);

// A move of the held pointer to client pixel (x, y).
bool Move(Aim& aim, long x, long y);

// The pointer taken from the OS, as a walk takes it, and moved to the middle of the game window: for a press on the world,
// where there is no widget to aim at. False without a window.
bool MoveToWindowCentre(Aim& aim);

// The held pointer given back to the OS.
void Release();

// True while `widget`'s rect and the window's client size are still the ones the aim settled on and the target still reads
// hovered; when either moved or the hover went this logs it and forgets them, so the next AimAtWidget settles again.
bool StillOn(Aim& aim, void* widget);

enum class Pressed {
    Sent,        // the button-down was posted
    NoWindow,    // the game window was not found to post to
    Moved,       // no press, ask again: the rect moved since the aim settled, the game was only now told it is active, or a
                 // press now could be taken as the tail of the click that closed a window of ours (ui/native_keys)
};

// The button at the aim's pixel; `widget` is the one just aimed at (null after AimAtPoint, which keeps no rect), checked
// with StillOn so a press never lands on a stale point. The release goes a tick after the press: the caller keeps its own
// posted-down state, and the window's messages arrive in order.
Pressed PostDown(Aim& aim, void* widget);
bool PostUp(const Aim& aim);

// Whether Slate took a posted button-down. A press that reached the window's queue is not a press the button saw (about 4
// of 17 runs of the binds drill lost its first one, and the logs of a pass and a fail were the same), so the
// button-up waits on what the button itself reads: UButton::IsPressed, true from the message that carries the down until
// the one that carries the up. This is a read of a STATE, never a clock: the ticks below only bound how long a press may
// be missing before it counts as lost.
constexpr int kPressTicks = 30;      // ticks after PostDown a button may read unpressed before the press counts as lost
constexpr int kPressAttempts = 3;    // presses of one button before the drill gives up

// The text a drill ends INVALID with on Landing::GaveUp.
inline constexpr const char* kNeverPressedText = "the button never took a press";

enum class Landing {
    Wait,      // the button has not read pressed yet: ask again next tick
    Landed,    // it reads pressed (or has no press state to read): post the button-up
    Lost,      // kPressTicks passed unpressed: the press did not register, nothing is posted, the caller aims again
    GaveUp,    // kPressAttempts presses in a row did not register: the caller ends INVALID with kNeverPressedText
};

// The step between PostDown and PostUp, asked every tick: Landed once the button reads pressed, so the up is posted only on
// a press Slate took. `widget` is the one pressed (null after AimAtPoint: nothing to read, so Landed at once); `what`
// names it in the log. On Lost it logs `press N did not register on <what>; re-aiming` and drops the settled aim, so
// AimAtWidget settles and checks the hover again before the next PostDown. A widget that is no UButton (a slider, a combo)
// has no press state: its press is not checked, and that is said once. With drill_press_open_loop on this always says
// Landed (the red arm). Reset of the attempts: a Landed or a GaveUp.
Landing AwaitPress(Aim& aim, void* widget, const char* what);

// Asked every tick after PostUp: true once the click has been handled to its end. Slate completes a click, and calls the
// delegates of the button it landed on, inside the message that carries the button-up, so once that message has left the
// game window's queue and a game-thread drain has begun since, an effect the click was to have has happened and one that
// has not never will. The caller judges the effect first and asks this only when it is missing: a FAIL decided on it is
// said at that moment, not at a bound. Reset by Forget.
bool ClickHandled(Aim& aim);

// Asked once ClickHandled is true and the effect is missing, before a FAIL: logs what happened between the press and the
// release (coop/dev/click_trace.h) and returns what from outside the game took the click, the text the drill ends INVALID with.
// Null means that nothing from outside was seen to: the missing effect is a FAIL, and the logged line says how the click went.
// The drill does not press again: a second press would hide a button that does nothing. A drill that judges the effect later
// passes false, and a click that was not lost then logs nothing.
const char* LostClick(bool effectMissing = true);

}  // namespace coop::dev::posted_click

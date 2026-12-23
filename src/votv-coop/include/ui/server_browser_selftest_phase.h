// ui/server_browser_selftest_phase.h -- what the browser self-check's phase files share with the ladder
// (server_browser_selftest.cpp): the frame a tick hands a phase, what a phase answers, and the posted input they press
// with. The ladder owns the phase counter and the clock; a phase file owns its numbers, its state and its verdicts.
// Every press is a posted window message (coop/dev/posted_click, coop/dev/game_window): the mouse and the keyboard stay
// the person's, and the game window needs no focus. Game thread only.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>

namespace ui::server_browser_selftest {

// How long a shot holds still: mp.py polls the log every 3 s.
constexpr uint64_t kShotHoldMs = 6000;
// Rows arrive over HTTP; 30 s covers a cold fetch at the 5 s cadence.
constexpr uint64_t kRowWaitMs  = 30000;
// The bound on a wait for posted input to be read, or for a state to show: past it a phase says INVALID, never FAIL.
constexpr uint64_t kWaitMs     = 5000;

// What one tick hands a phase: the browser's own widgets (any may be null), the game window's client size, the clock and
// the ladder's shared hold.
struct Frame {
    void*       scrim;
    void*       list;
    void*       exitBtn;
    int         w;
    int         h;
    uint64_t    nowMs;
    uint64_t&   holdUntilMs;
};

// What a phase tells the ladder.
struct Move {
    enum class Kind { Advance, Hold, End, Jump };
    Kind kind;
    int  to;   // Jump: the counter's new value; the next tick runs that phase
};
inline Move Advance()      { return {Move::Kind::Advance, 0}; }   // the phase is done: the counter moves on
inline Move Hold()         { return {Move::Kind::Hold, 0}; }      // the phase waits: ask again next tick
inline Move End()          { return {Move::Kind::End, 0}; }       // a verdict ended the run: no later phase runs
inline Move Jump(int to)   { return {Move::Kind::Jump, to}; }

// How one posted click stands.
enum class Click {
    Waiting,   // under way: ask again next tick
    Done,      // Slate has handled the release: an effect the click was to have is there, and one that is not never will be
    NoRect,    // the widget had no rect to aim at when the click was to begin; nothing was posted or logged
    Invalid,   // the click did not land: `<verdict> INVALID` is logged
};

// One click on `widget`, asked every tick of a click phase until it answers something but Waiting. With `point` (widget
// space) the pointer goes there instead and `widget` is null. One click is under way at a time.
Click ClickStep(void* widget, const char* verdict, const char* what, const ue_wrap::FVector2D* point = nullptr);

// When the last click's release was posted (GetTickCount64).
uint64_t LastReleaseMs();

// Whether Slate reports a rect of at least one unit for `w`.
bool Usable(void* w);

// The held pointer posted to client pixel (x, y), and whether the window procedure has read it there.
void MovePointer(long x, long y);
bool PointerAt(long x, long y);

// InputPosted after keys or a wheel notch are posted; InputRead is then true once no message of [first, last] is left in
// the game window's queue and a game-thread drain has begun since.
void InputPosted();
bool InputRead(unsigned first, unsigned last);

// Whether the held pointer sits inside a widget's rect, in the space the rects are read in: 1 or 0.
int CursorInside(void* w);

}  // namespace ui::server_browser_selftest

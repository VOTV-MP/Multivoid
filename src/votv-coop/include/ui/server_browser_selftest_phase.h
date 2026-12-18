// ui/server_browser_selftest_phase.h -- what the browser self-check's phase files share with the ladder
// (server_browser_selftest.cpp): the frame a tick hands a phase, what a phase answers, and the aim and hold helpers.
// The ladder owns the phase counter and the clock; a phase file owns its numbers, its state and its verdicts.
// Game thread only.

#pragma once

#include <cstdint>

namespace ui::server_browser_selftest {

// How long a shot holds still: mp.py polls the log every 3 s.
constexpr uint64_t kShotHoldMs = 6000;
// Rows arrive over HTTP; 30 s covers a cold fetch at the 5 s cadence.
constexpr uint64_t kRowWaitMs  = 30000;

// What one tick hands a phase: the browser's own widgets (any may be null), the foreground client's size and window,
// the clock and the ladder's shared hold.
struct Frame {
    void*       scrim;
    void*       list;
    void*       exitBtn;
    void*       hwnd;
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

// Place the pointer at a point in Slate's absolute space (desktop pixels). Defined in server_browser_selftest.cpp,
// which every aim of the ladder goes through.
void PlaceCursorOnAbsolute(float absX, float absY);

// Move the pointer to a point of the foreground window's client area.
void MoveToClient(const Frame& f, int cx, int cy);

// Whether the cursor sits inside a widget's rect, in the space the rects are read in: 1 or 0.
int CursorInside(void* w);

}  // namespace ui::server_browser_selftest

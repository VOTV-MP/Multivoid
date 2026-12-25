// coop/player/away_state.h -- whether this player's screen is away from the game: the pause menu has been up, or the game's
// window has not been in front, for kAwayAfterMs without a break (going from one to the other is no break). It says where
// the screen is, not that nobody sits at it. The answer is this player's pose bit (coop/net/protocol.h, kStateBitAway), and
// every other player's plate draws a mark by it. Game thread.
//
// Both terms are read on every tick although the menu's functions and Windows' activation announce themselves: the clock
// needs a tick in any case, the menu's own answer is one byte and cannot be missed over a world change, a game started
// behind another window gets no activation message, and the polled window answer already serves the voice and every key,
// so a second record could disagree with it. MTA listens for the focus change (CClientGame.cpp:7134,
// OnWindowFocusChange) and tells only its own scripts; no other player learns it.

#pragma once

#include "coop/input/input_owner.h"

#include <cstdint>
#include <optional>

namespace coop::away_state {

inline constexpr uint64_t kAwayAfterMs = 3000;

// The clock apart from what feeds it.
struct Clock {
    uint64_t sinceMs = 0;    // when the run of inattention began
    bool     running = false;
};

// True once `inattentive` has held for kAwayAfterMs without a break; false at once when it does not. Pure.
bool Step(Clock& clock, bool inattentive, uint64_t nowMs);

// The steady clock, in the milliseconds Tick takes.
uint64_t NowMs();

// Reads both terms and advances the clock. Every tick on which this player's pose is streamed. A world change needs no
// reset, since the pump does not run inside a map load and the first tick after one reads both terms anew.
void Tick(uint64_t nowMs);

// Clears the clock and the answer, as a new session starts: a run of inattention left by the last one is not this one's.
// Called from the session's start, before its first tick.
void Reset();

// The last Tick's answer.
bool Away();

// The clock's selftest, on stated times; once per process. coop/player/away_state_selftest.cpp.
void RunSelftest();

// [dev] The away drill's seams (coop/dev/away_drill.h), off outside it. Game thread.
// What Tick takes for Windows' answer about the foreground, nullopt to ask Windows.
void DevFront(std::optional<coop::input::input_owner::Front> front);
// Tick reads the pause menu as down.
void DevIgnoreMenu(bool on);
// Called at the end of each Tick with the time Tick was given, so the drill reads the answer on the tick it was made.
void DevAfterTick(void (*fn)(uint64_t nowMs));

}  // namespace coop::away_state

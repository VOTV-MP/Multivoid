// coop/player/death_screen.h -- the screen a death leaves behind: the black screen widget, the game-over sequence, the
// damage indicator and its full-screen red, the blood-loss effect, and the window of retries that follows a revive until
// they are gone. The
// revive (coop/player/death_revive) calls these; none of them decides that anyone revives. Local to this machine, no
// wire.

#pragma once

#include <cstdint>

namespace coop::death_screen {

// The cleanup window: how many pump ticks after a revive the cleanup is re-attempted, and how many ticks apart. The
// measured case needs ONE attempt; each is a no-op once the artifact is gone, and the run stops the moment all four
// read clear. The stride is not cosmetic: the stuck case -- an effect actor whose own tick never destroys it -- would
// otherwise ask for the bloodLoss actors on 120 consecutive pump ticks. Same wall-clock window, an eighth of the
// asks. A
// refused travel's own black-screen window in death_revive runs on the same two numbers.
inline constexpr int kScreenCleanupTicks = 120;
inline constexpr int kScreenCleanupStride = 8;

// Resolve the screen verbs, together and once: the revive's arm waits for them. False while the classes that declare
// them are not listed yet, and for good when a loaded one lacks a verb. Game thread.
bool Resolve();

// Detach every black screen on the viewport now (the widget a travel's site puts up, which only the travel would
// dispose of). True once none is on it. Game thread.
bool ClearBlackScreen();

// End the game-over sequence a Bad Sun's or the Evil's death started, and take its screen off: its text is cut where it
// is, and its own travel to the menu never comes. True once none stands. Game thread.
bool ClearGameOver();

// Clear the damage indicator's four accumulators. Returns the largest value found after the write, or a negative
// number if the chain did not resolve; `outBefore` gets the largest before it. Game thread.
float ClearDamageIndicator(float* outBefore = nullptr);

// Collapse the damage indicator's full-screen red image, its authored default. Game thread.
void CollapseDamageFull();

// Expire the blood-loss effect's actors. Returns how many live ones were found, or a negative number if the class or
// its time did not resolve; `outWorstTime` gets the longest time they had left. Game thread.
float ExpireBloodLoss(float* outWorstTime = nullptr);

// Open the cleanup window of a revive that completed. Game thread.
void BeginCleanup();

// Run the open window and the census that follows it; no-op when neither is due. Every pump tick, game thread.
void TickCleanup();

// How many revives' screen cleanups have ended, cleared or given up; a cleanup cut short by another revive or a session
// start is not counted. A drill waits on it rather than a clock. Any thread.
uint32_t CleanupsEnded();

// Drop an open window and a pending census for a new session. Called by death_revive's own OnSessionStart, on the
// session's thread.
void OnSessionStart();

}  // namespace coop::death_screen

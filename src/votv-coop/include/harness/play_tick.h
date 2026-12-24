// harness/play_tick.h -- the play loop's body of a frame: one session tick and tail of a running play
// loop, on the game thread (harness/pump's Play phase), and the gameplay-world question it and the loop
// both ask.

#pragma once

namespace coop::net { class Session; }

namespace harness::play_tick {

// Whether a gameplay world is up now, a degraded world reader counted as one. Any thread.
bool InGameplayWorld();

// Whether this process auto-loaded a gameplay world of its own at boot. Once, before the first frame.
// Timeline thread.
void SetBootedIntoGameplay(bool bootedIntoGameplay);

// Whether a leave of this world for the menu is under way. harness/join_leave says it as one begins and ends, so no
// frame sees a session ended by a stop site and not yet the leave that stop began. Timeline thread.
void SetLeaving(bool leaving);

// The body of one frame. Game thread.
void Run(coop::net::Session& session);

}  // namespace harness::play_tick

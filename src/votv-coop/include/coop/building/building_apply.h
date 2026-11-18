// coop/building/building_apply.h -- a client builds and updates its copies of the host's walls and posters.
//
// An op of the host's (building_state: birth, state, destroy) names a piece by its element id. A piece with a bound copy
// takes its record at once through the actor's own loadData, resolved up the class chain (a wet wall, a radioactive wall
// and three posters declare none), and a wall the host damaged since it loaded gets the crack the host's damage body writes,
// health/100 (ue_wrap/actors/custom_wall): the load restores health/maxHealth. A piece with none waits in a table keyed by
// the id, never as a row before an actor exists. The table is resolved when the replay has settled
// (building_adopt::OnReplaySettled), or at once if it has: a copy found is bound and updated; a piece no copy answered for,
// or no replay named, is spawned at the record's transform; a refused or unresolved one is counted and left, since a second
// copy is worse than a missing one. A destroy goes through building_join::DestroyPiece (a nail's drop held back), is held
// and retried while that watch settles, and is remembered until the settle for an id nothing holds yet. building_inert
// cancels the client's own bodies and lets this module's calls through (InApply). Game thread.

#pragma once

#include <cstdint>

namespace coop::building_apply {

// Registers with the wire's receive edge and the adoption's settle. Idempotent; called once when the lane is installed.
void Install();

// Per tick: held destroys are retried when the nail watch has settled, and a lookup that had no answer is asked again
// when the key index's table moved. A flag read while nothing waits.
void Tick();

// The session ended or the world changed: the table, the remembered destroys and what is held go.
void Clear();

// Whether this module's own call is running, for the rows that cancel a client's bodies.
bool InApply();

// Whether the op for `eid` still waits in the table (a drill reads this).
bool IsPending(uint32_t eid);

// What the module did, for the drill's line and its reds.
struct Stats {
    unsigned long long applied = 0;         // a record went into a bound copy
    unsigned long long spawned = 0;         // a copy was built
    unsigned long long destroyed = 0;       // a copy was destroyed
    unsigned long long unknownDestroy = 0;  // a destroy for an id nothing here holds, after the settle
    unsigned long long refused = 0;         // left alone: refused or unresolved adoption, mismatched class or key, a failed spawn
};
const Stats& GetStats();

}  // namespace coop::building_apply

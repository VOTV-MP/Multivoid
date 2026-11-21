// coop/building/building_apply.h -- a client builds and updates its copies of the host's walls, posters and nails.
//
// An op of the host's (building_state: birth, state, destroy) names a piece by its element id. A piece with a bound copy
// takes its record at once through the actor's own loadData, resolved up the class chain (a wet wall, a radioactive wall
// and three posters declare none), and a wall the host damaged since it loaded gets the crack the host's damage body
// writes, health/100 (ue_wrap/actors/custom_wall): the load restores health/maxHealth. A piece with none waits in a table
// keyed by the id, never as a row before an actor exists. The table is resolved when the replay has settled
// (building_adopt::OnReplaySettled), or at once if it has: a copy found is bound and updated; a piece no replay named is
// spawned at the record's transform, and so is a replay's that no copy answered for, once the join's load tail has settled;
// a refused or unresolved one is counted and left, since a second copy is worse than a missing one. A destroy goes
// through building_join::DestroyPiece, is held while the nail watch settles, and is remembered until the settle for an
// id nothing holds. A nail copy's record is followed by its link (building_nail). building_inert cancels the client's own
// bodies and lets this module's calls through (InApply). MTA applies an add at once, its ids always resolving
// (reference/mtasa-blue/Client/mods/deathmatch/logic/CPacketHandler.cpp:2723-2770); a table holds the ops of a piece the
// joiner's world may not hold yet. Game thread.

#pragma once

#include <cstdint>

namespace coop::building_apply {

// Registers with the wire's receive edge and the adoption's settle. Idempotent; called once when the lane is installed.
void Install();

// Per tick: held destroys are retried when the nail watch has settled, a lookup that had no answer is asked again when the
// key index's table moved, and a replay's piece waiting for the load tail is asked again once it has. A flag read while
// nothing waits.
void Tick();

// The session ended or the world changed: the table, the remembered destroys and what is held go.
void Clear();

// Whether this module's own call is running, for the rows that cancel a client's bodies.
bool InApply();

// Whether the op for `eid` still waits in the table (a drill reads this).
bool IsPending(uint32_t eid);

// Whether a destroy for `eid` is held for the nail watch to settle (a drill reads this).
bool DestroyHeld(uint32_t eid);

}  // namespace coop::building_apply

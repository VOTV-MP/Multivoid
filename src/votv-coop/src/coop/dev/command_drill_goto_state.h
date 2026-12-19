// coop/dev/command_drill_goto_state.h -- the gotostate arm's subject states: how the drill's caller is put in one.
// Private to coop/dev. Dev only; game thread.
//
// Ragdolled and dead go through the game's own verbs (ragdollMode; the lethal hit the revive drills deal). Seated walks
// the caller to an ATV with the director, as the ATV drills do, because the host admits a seat only to a puppet that
// stands within reach of it, then sits through atv_seat.

#pragma once

#include "coop/dev/director/director.h"

#include <cstdint>
#include <string>

namespace coop::dev::goto_state {

inline constexpr int kWalkDeadlineS = 400;   // the director's bound on a walk: it ends the walk, the drill says INVALID

enum class Subject : uint8_t { Stand, Ragdoll, Seated, Dead };
enum class Entry : uint8_t { Pending, In, Unmeasured, Failed };

// One tick of putting the local player `me` (slot `self`) in `subject`. Pending while it works, In once it is.
// Unmeasured (the state could not be reached: `why` says what) never counts as a result; Failed is a walk the
// director failed.
Entry Enter(Subject subject, void* me, int self, std::string& why);

// What the player reads as now, for the measure line.
void Read(void* me, int self, bool& seated, bool& ragdoll, bool& dead);

// The leg is measured: takes the player out of the state it was put in (wakes a ragdoll).
void Leave(Subject subject, void* me);

// A walk ended in state 2: true when it measured nothing (the deadline, the session ended, never started), false
// when the director failed it with a reason of its own. `why` names the reason.
bool Unfinished(const coop::director::BackgroundWalk* walk, std::string& why);

// A new run or a new leg: the attempt starts over and a walk in flight is cancelled.
void Reset();

}  // namespace coop::dev::goto_state

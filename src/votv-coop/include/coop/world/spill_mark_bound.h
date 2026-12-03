// coop/world/spill_mark_bound.h -- what a poo is to the spill lane, and the bound the host puts on a client's mark intents.
// See coop/world/spill_sync.h.
//
// A client's blood drops and the splat of its own step on a poo reach the host as intents (SpillIntent). A bleeding body
// lets a drop fall at most every 0.25 s (effect_bloodLoss_C's timer is clamped to 0.25..5 s), so a real client's marks are
// a trickle; a poo's splat from a step needs a poo on the host to have been stepped on.

#pragma once

#include "ue_wrap/core/types.h"

namespace coop::spill_sync {

// A poo of any kind: its class or an ancestor is prop_poo_C. A class lookup and a short walk up the actor's class chain; safe
// inside a FinishSpawningActor callback (the game thread).
bool IsPoo(void* actor);

enum class MarkVerdict { Ok, Rate, NoPoo };

// HOST: whether a mark intent from `slot` at `at` is within bounds. Rate: the slot's token bucket is empty. NoPoo: `poo` is set
// and no live prop_poo_C (or kind of it) lies within a few metres of `at` on the host. Spends a token even when the poo check
// then refuses, so a flood of refused intents costs the host no more than a flood of good ones. Game thread.
MarkVerdict JudgeMark(int slot, bool poo, const ue_wrap::FVector& at);

// Every slot's bucket full again (a session's end).
void ResetMarkBudgets();

}  // namespace coop::spill_sync

// coop/world/spill_mark_bound.h -- what a poo is to the spill lane. See coop/world/spill_sync.h.
//
// A client's blood drops and the splat of its own step on a poo reach the host as intents (SpillIntent); a poo's splat from a
// step needs a poo on the host to have been stepped on, which this file answers (the budgets are spill_intent_judge's).

#pragma once

#include "ue_wrap/core/types.h"

namespace coop::spill_sync {

// A poo of any kind: its class or an ancestor is prop_poo_C. A class lookup and a short walk up the actor's class chain; safe
// inside a FinishSpawningActor callback (the game thread).
bool IsPoo(void* actor);

// HOST: whether a live prop_poo_C (or a kind of it) lies within a few metres of `at`. Game thread.
bool PooNear(const ue_wrap::FVector& at);

}  // namespace coop::spill_sync

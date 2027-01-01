// ue_wrap/actors/slapper_summoner.h -- engine access for slapperSummoner_C, the component on a thing that is an Ariral's:
// carried past its radius, its tick bears an arirSlapper_C at the thing's starting place. Engine-wrapper layer
// (principle 7): reflected reads, with no gameplay, network or coop state. Game thread.

#pragma once

#include "ue_wrap/core/types.h"

namespace ue_wrap::slapper_summoner {

struct State {
    void* thing = nullptr;  // the actor the component is on
    FVector start{};        // where the thing stood at its begin play
    float radius = 0.f;     // how far from `start` the thing may be before the tick acts
    bool spawned = false;   // it has borne its slapper
};

// False when the component's class declares one of the fields elsewhere or not at all, or it has no owner.
bool Read(void* component, State& out);
// Writes `start`, as its begin play did from the thing's place. False when the field does not resolve.
bool SetStart(void* component, const FVector& start);

}  // namespace ue_wrap::slapper_summoner

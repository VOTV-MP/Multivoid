// ue_wrap/actors/prop_rest.h -- a prop's rest, kept across a body of the game that wakes it.
//
// Some of the game's bodies switch a prop's simulation off and on or tie a constraint to it (a save record's loadData, a
// nail's link), which wakes the prop's body. One that hangs asleep in the air falls then. Ask before the body runs, put back
// after it. Game thread.

#pragma once

namespace ue_wrap::prop_rest {

// The prop's mesh when its body simulates and sleeps, else null: not a prop, no body, awake, or held still by its flags.
void* RestingMesh(void* propActor);

// After the game's body ran: `mesh`, the RestingMesh asked before it, sleeps again where it is. True when it had been woken.
bool SleepAgain(void* propActor, void* mesh);

}  // namespace ue_wrap::prop_rest

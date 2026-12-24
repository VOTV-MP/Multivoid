// ue_wrap/actors/alien_dropper.h -- the Halloween horde's saucer (ufoAlienDropper_C): its state and the verbs its graph calls.
//
// Engine access only (principle 7); every call is made on the game thread.

#pragma once

#include <vector>

namespace ue_wrap::alien_dropper {

// Every live dropper of this machine, its own and the copies of another's.
std::vector<void*> Droppers();
bool IsDropper(void* actor);

bool Arrived(void* dropper);   // its descent ended
bool Rising(void* dropper);    // its timeline runs in reverse: it leaves
bool Powered(void* dropper);   // its power effect is on
float SaucerOffset(void* dropper);   // how far its saucer is from where it hovers, cm; 0 when it does not read

bool Descend(void* dropper);   // forceDeploy, the graph's own verb
bool Rise(void* dropper);      // the effect off and the timeline reversed from its end, as the graph leaves
// The power as the graph gives it: the effect on and attached to `body`'s root, and the 0.1 s `healer` timer, whose body
// reads this machine's save slot. False when either did not take.
bool GivePower(void* dropper, void* body);

}  // namespace ue_wrap::alien_dropper

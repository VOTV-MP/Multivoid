// coop/creatures/furfur_dream.h -- the nightmare a guest has after the Furfur that haunted it.
//
// In single player a Furfur that fades in sight bears a wendigoDreamer, and the next nightmare is its dream. For a
// Furfur that haunts the host that dreamer is the game's own and stays the host's (coop/world/shared_births). For one
// that haunts a guest the host bears none: the guest notes where the Furfur faded in its sight (the host's FurfurState),
// and its own roll (coop/player/nightmare_roll) asks here. Game thread.

#pragma once

#include "ue_wrap/core/types.h"

namespace coop::furfur_dream {

// CLIENT: the Furfur that haunts this player faded in its sight, at `at`.
void Note(const ue_wrap::FVector& at);

// CLIENT: the Furfur's dream class for this player's nightmare, once, when it is within 50 m of where it saw it; null
// otherwise, and the game picks the dream.
void* TakeDream();

// Session end: nothing is waiting.
void OnDisconnect();

}  // namespace coop::furfur_dream

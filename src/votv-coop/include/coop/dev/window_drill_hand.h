// coop/dev/window_drill_hand.h -- [dev] the window drill's hand and glass: a sponge made and held, the window's own verbs, a point on
// its glass, and whether the host sees a client within reach of it. No state of the drill's: the engine in, an answer out. Game thread.

#pragma once

#include "ue_wrap/core/types.h"

namespace coop::net { class Session; }

namespace coop::dev::window_drill {

// The window's own dirtify, called as its timer calls it.
bool CallDirtify();
// A point on the glass, `dx` centimetres along the window's own right.
bool GlassPoint(float dx, ue_wrap::FVector& out);
// A sponge spawned and held as the player's own pickup holds one: null, or why it failed.
const char* PickUpSponge();
// The sponge in the local hand, with water in it; null while the hand's item is not made.
void* HeldSponge();
// The window's cleanAtPoint(sponge, point).
bool CleanAt(void* sponge, const ue_wrap::FVector& at);
// HOST: a world-ready client's body, as this host last streamed it, stands within `reachCm` of the window's bounds.
bool ClientInReach(coop::net::Session& s, float reachCm);

}  // namespace coop::dev::window_drill

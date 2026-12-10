// coop/props/prop_act_fire.h -- fire is the host's: a burning element's fire runs on the host's copy alone, and every peer's
// copy shows it.
//
// 0.9.0n comp_flammable_C is the fire of an element: `ignite_s(fuel)` starts it (sound, `isBurning`, the burning emitter, a spread
// timer and a tick), its tick burns fuel and calls `extinguish` at 0, `spreadFire` damages the owner and ignites neighbours by
// roll, and `extinguish` ends it and destroys the component. Each peer ran its own. Now the host's copy is the one writer:
// a peer's copy of a Prop element or a ground fire (fire_C) runs none of the four (their PREs cancel the body), and shows the
// host's fire through the state engine (coop/props/prop_act_state; the fire aspect, kind 10) or the world-actor lane. Any other
// owner (an NPC, a kerfur, a building, a decal, a toilet, a chip pile, eriePlush, a player) keeps its local fire: a named gap, as on
// main. MTA: the server sets an element on fire and broadcasts it
// (CStaticFunctionDefinitions.cpp:970, CElementRPCs.cpp:861). Game thread.

#pragma once

#include <cstdint>

namespace coop::prop_act_fire {

// The wire kind of the fire aspect (PropActState): one byte, burning.
inline constexpr uint8_t kFireKind = 10;

// The write latch: the aspect's own write of the host's fire onto a copy runs the owner's ignite or extinguishFire inside this
// scope, and the copy's own-fire cancels let those calls through while it is open. Game thread.
bool Applying();
// Whether `actor` is bound to a Prop element: the only owners the fire aspect carries (a world actor's fire is its own, and a
// player's burning is each player's own).
bool IsPropElement(void* actor);
class ApplyScope {
public:
    ApplyScope();
    ~ApplyScope();
    ApplyScope(const ApplyScope&) = delete;
    ApplyScope& operator=(const ApplyScope&) = delete;
};

// What this peer has done this session, which the [dev] fire drill reads for its events. A read.
struct Counts {
    unsigned tickCancelled = 0;         // CLIENT: a copy's own fire tick cancelled
    unsigned spreadCancelled = 0;       // CLIENT: a copy's own spread cancelled
    unsigned igniteCancelled = 0;       // CLIENT: a copy's own `ignite_s` cancelled
    unsigned extinguishCancelled = 0;   // CLIENT: a copy's own `extinguish` cancelled
    unsigned ranOn = 0;                 // CLIENT: a copy's own fire body that ran because the drill's red arm let it
};
Counts Read();

// Registers the watches once for the process. Idempotent; called every load tick.
void Install();

// Settles the watches: said once, live or dead. Every gameplay tick.
void Tick();

// Session end: the counts say themselves when any moved, then go.
void OnDisconnect();

}  // namespace coop::prop_act_fire

// coop/creatures/hit_target_creature.h -- a parked creature as the target of a client's hit (coop/player/hit_intent).
//
// The client half claims a swing at a parked family's mirror and plays the family's hit feedback at once, a cosmetic
// prediction. A lane whose own act a swing belongs to has the claim cancel it and send nothing (SetActOfSwing). The host
// half names the creature an intent's element id stands for and runs the creature's own addDamage with a null damager.
// A basalt pillar (coop/world/hexpillar_sync) is a target in the same way. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
struct HitIntentPayload;
}  // namespace coop::net

namespace coop::hit_intent {
struct Swing;
}  // namespace coop::hit_intent

namespace ue_wrap::script_gate {
struct Call;
}  // namespace ue_wrap::script_gate

namespace coop::hit_target_creature {

// CLIENT: the element id of the parked creature mirror this addDamage call strikes, when this machine's own player is
// the damager; else kInvalidId. A claim fills `swing` (the one read of the call the sender then uses) and plays the
// family's hit feedback before it returns. When `swung` (a swing's call, not a shot's), a swing that is part of another
// act (SetActOfSwing) is kClaimedUnsent: the call is cancelled and nothing is sent. A shot's hit is no press of the
// hand, so it is never taken for one.
uint32_t ClientClaim(const ue_wrap::script_gate::Call& c, coop::hit_intent::Swing& swing, bool swung);

// CLIENT: whether this machine's swing at the creature mirror `creature` belongs to an act another lane asks of the
// host, as a press that cuts does. One lane sets it, once, at its install.
using ActOfSwing = bool (*)(void* creature);
void SetActOfSwing(ActOfSwing act);

// HOST: the live parked-family creature the element id names (an Npc's, or a family's own prop's), else null.
void* HostTarget(uint32_t eid);

// HOST: whether a struck point on this target is judged to its body (hit_judge::NearBody) instead of its origin: a basalt
// pillar, which stands up to 20 m over its origin.
bool JudgedByBody(void* target);

// HOST: run the creature's own addDamage with a null damager, with the damage the judge allowed. `swinger` is the guest
// the host's copy of the blow's own look is held back from, -1 for none. False when the call did not run.
bool HostApply(uint32_t eid, const coop::net::HitIntentPayload& judged, int swinger);

// Net disconnect: the once-per-session log latch is forgotten.
void OnDisconnect();

}  // namespace coop::hit_target_creature

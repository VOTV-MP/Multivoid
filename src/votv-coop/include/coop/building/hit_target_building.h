// coop/building/hit_target_building.h -- a host's wall as the target of a client's hit (coop/player/hit_intent).
//
// The client half claims a swing at the copy of a health wall (customWall_C and the wet and radioactive walls) and cancels
// the call, as a creature's is: the wall's health is the host's. The host half names the wall an intent's element id stands
// for and runs the wall's own addDamage with a null damager, which reaches `damage` and so the building lane's state send. A
// nail is not claimed: a hit on one destroys it, a different end state. Game thread.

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

namespace coop::hit_target_building {

// CLIENT: the element id of the building mirror this addDamage call strikes, when the object is a health wall, this machine's
// own player is the damager and the session is the lane's (the same test as building_inert's cancel, so its dev reds free the
// wall); else kInvalidId. kClaimedUnsent for a wall copy bound to no element yet: the call is cancelled, nothing is sent, and
// the swing is counted (UnboundCount). A claim fills `swing`.
uint32_t ClientClaim(const ue_wrap::script_gate::Call& c, coop::hit_intent::Swing& swing);

// HOST: the live health wall the element id names, else null.
void* HostTarget(uint32_t eid);

// HOST: run the wall's own addDamage with a null damager, with the damage the judge allowed. False when the call did not run.
bool HostApply(uint32_t eid, const coop::net::HitIntentPayload& judged);

// Net disconnect: the once-per-copy log latches are forgotten and the [dev] counters below start again at 0.
void OnDisconnect();

// [dev] CLIENT: the swings at a wall copy bound to no element that were cancelled and sent nowhere.
uint32_t UnboundCount();

// [dev] CLIENT: the swings at a wall the red arm hit_off declined to claim.
uint32_t DeclinedCount();

// [dev] CLIENT: the path of an addDamage through ClientClaim. AskedCount: calls that reached it (any object). WallEntryCount:
// those on a health wall. Of those, the exits that said nothing: NotInertCount (the client is not inert), NotLocalSwingCount
// (the swing is not read as this machine's own player's), NotLiveActorCount (the object is not the mirror's live actor of its eid).
uint32_t AskedCount();
uint32_t WallEntryCount();
uint32_t NotInertCount();
uint32_t NotLocalSwingCount();
uint32_t NotLiveActorCount();

}  // namespace coop::hit_target_building

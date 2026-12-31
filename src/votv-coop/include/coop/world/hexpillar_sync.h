// coop/world/hexpillar_sync.h -- the basalt pillars (hexpillar_C) are the host's, on every player's machine.
//
// A dug-up hexagonal stone turns into a pillar. A pillar grows for minutes by random steps and seeds more beside it, so each
// machine's own would differ. They are world actors (coop/world/world_actor_sync): a client's game bears none
// (coop/world/shared_births, a save load's included), and the host's are mirrored with their tick off. This lane adds:
//   * the growth: in the birth blob, for a new pillar and a joiner; then one HexPillarGrow a second for those that grew;
//   * the pillars that stood before the session, enrolled once;
//   * the end: a client's swing or shot at its copy is asked of the host (coop/creatures/hit_target_creature), which
//     judges the struck point to the pillar's body, not its foot (hit_judge::NearBody), and nothing else hurts the copy
//     (coop/props/prop_damage_gate). The host's own break ends every copy.
// Growth only rises, so of two values the higher is the newer. Game thread.

#pragma once

#include <cstddef>
#include <cstdint>

namespace coop::net {
class Session;
struct HexPillarGrowPayload;
}  // namespace coop::net

namespace coop::hexpillar_sync {

inline constexpr size_t kBirthBytes = sizeof(float);  // the birth blob: the growth

void Install(coop::net::Session* session);
void Tick();
void OnDisconnect();

// HOST: the pillar's growth into `out` (kBirthBytes). False when it did not read.
bool ReadBirth(void* pillar, uint8_t* out);

// CLIENT: the blob onto the copy, between its deferred begin and its finish. False for a blob that is not a growth.
bool SeedBirth(void* pillar, const uint8_t* blob, uint8_t len);

// CLIENT, the world-actor lane's: a mirror was made (a growth that came before it is drawn), and the host ended one.
void OnMirrorMaterialized(uint32_t eid, void* actor);
void OnMirrorEnded(uint32_t eid);

// CLIENT: what grew on the host. The count was checked against the length at the receive edge.
void OnGrow(const coop::net::HexPillarGrowPayload& p);

// CLIENT: whether `actor` is this machine's copy of a host's pillar.
bool IsMirror(void* actor);

// HOST: the live pillar the element id names, else null.
void* HostPillar(uint32_t eid);

namespace dev {
bool Red(const char* arm);  // [dev] the drill's red arm (the row hexpillar_red)
void WalkAgain();           // [dev] HOST: what stands is enrolled once more at the next tick
bool Walked();              // [dev] HOST: that walk over what stands has run
uint32_t GrowRounds();      // [dev] HOST: the growth rounds gone out; the red `grow` counts them and sends nothing
uint32_t GrowDue(uint32_t eid);  // [dev] HOST: the round count by which what pillar `eid` has drawn so far has gone out
}  // namespace dev

}  // namespace coop::hexpillar_sync

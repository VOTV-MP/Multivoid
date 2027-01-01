// coop/building/laid_faucet.h -- the garden faucet (faucet_C), a building piece a guest puts in the ground from its hand.
//
// The game's click with a prop_faucet in the hand puts a faucet_C where the player looks, when that is earth (the item's own
// `Filter`) with water within 2 m under it, and ends the item. The act is asked and judged by coop/building/roll_act; this
// file holds what is the faucet's own: where it may stand, its place, the host's spawn and its water. Its tap is the appliance
// lane's and its hose coop/world/ground_hose_sync's, both by its save key. Game thread.

#pragma once

#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/hit_result.h"

#include <cstdint>

namespace coop::laid_faucet {

inline constexpr const wchar_t* kPieceClass = L"faucet_C";
inline constexpr const wchar_t* kItemClass = L"prop_faucet_C";

// The game's own two checks of a spot, the surface of `physMaterial` and the water under `at`; Unread when one did not run.
enum class Ground : uint8_t { Takes, Refuses, Unread };
Ground GroundAt(void* item, const ue_wrap::FVector& at, void* physMaterial);

// Where the game's click puts the faucet for `player` looking at `hit`: location, then pitch, yaw, roll. False when the
// player's turn does not read.
bool PlaceOf(void* player, const ue_wrap::hit_result::Hit& hit, float (&place)[6]);

// HOST: whether the ground at the place takes a faucet; the players' bodies and `item` do not count.
bool Stands(void* item, const ue_wrap::FVector& at);

// HOST: a faucet at the place, then `item` ended. Null when it could not be made, the item left as it was.
void* Put(void* item, const ue_wrap::FVector& at, const ue_wrap::FRotator& rot);

// The game's own `upd`: the water, its sound and the tick by the tap's state. A load writes the state alone.
void ShowWater(void* actor);

}  // namespace coop::laid_faucet

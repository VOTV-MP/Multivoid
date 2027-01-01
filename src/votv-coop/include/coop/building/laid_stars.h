// coop/building/laid_stars.h -- the ceiling stars (ceilingstars_C), a building piece stuck on the surface a player looks at.
//
// The game's click with a star spawner in the hand spawns the stars at the player's look, facing out of the surface, on
// anything that does not move by physics. The spawner is not spent. The act is asked and judged by coop/building/build_place;
// this file holds what is the stars' own: the place a look gives them, the host's check of it and the host's spawn.
// Game thread.

#pragma once

#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/hit_result.h"

namespace coop::laid_stars {

inline constexpr const wchar_t* kPieceClass = L"ceilingstars_C";
inline constexpr const wchar_t* kToolClass = L"prop_ceilingstarsSpawn_C";

// Where the game's click sticks the stars for a look at `hit`. False when the game sticks none there: nothing was struck, or a
// thing that moves by physics.
bool PlaceOf(const ue_wrap::hit_result::Hit& hit, ue_wrap::FVector& at, ue_wrap::FRotator& rot);

// HOST: whether the surface a guest names is there: something that does not move by physics, the players' bodies left out.
bool Surface(const ue_wrap::FVector& at, const ue_wrap::FRotator& rot);

// HOST: the stars at the place. False when they could not be made.
bool Stick(const ue_wrap::FVector& at, const ue_wrap::FRotator& rot);

}  // namespace coop::laid_stars

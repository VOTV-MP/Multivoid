// coop/world/explosion_recipe.h -- what the explosion lane's wire values mean and the parameters each
// explosion source blasts with. The values and the pill level's clamp are the wire's; the numbers per
// source are the source Blueprints' own, over explosion_C's defaults. Engine-free apart from the
// parameter struct; game thread.
#pragma once

#include "ue_wrap/world/explosion.h"
#include "ue_wrap/world/explosion_source.h"

#include <cstdint>

namespace coop::explosion_recipe {

// The wire's values. Anything else is not a value of the field.
// Atv is the lane's fourth family and never rides ExplosionRequest's wire (its own kind, AtvExplodeRequest); the
// receive refuses it there as malformed.
enum class RequestKind : uint8_t { Projectile = 1, Hand = 2, Self = 3, Atv = 4 };

// srcClass: 1 rocket, 2 sticky bomb, 3 grenade, 4 pipe bomb, 5 the player, 6 poop grenade, 7 soap grenade,
// 8 the signal desk, 9 rifle, 10 lemonade, 11 antique grenade; anything else maps to None.
ue_wrap::explosion_source::Kind KindOfSrcClass(uint8_t srcClass);
uint8_t SrcClassOf(ue_wrap::explosion_source::Kind k);

// A source that blasts in the hand of the player who holds it: what a Hand request may name.
bool IsHandSource(ue_wrap::explosion_source::Kind k);

// A finite level clamped to [0, 200]: the game adds up to 15 a drink with no cap. A non-finite level is
// refused before it gets here.
float ClampLevel(float pillLevel);

// explosion_C's own defaults with the source's own values over them (None gets the defaults alone).
// scale: the player's Lerp(0.2, 1, level/100) on all three axes; the desk's 0.5; 1 for every other source.
void RecipeFor(ue_wrap::explosion_source::Kind k, float clampedLevel, ue_wrap::explosion::Params& out,
               float scale[3]);

// Once per process; logs ALL PASS / n/m checks passed, and later calls return the first verdict silently.
bool RunSelftest();

}  // namespace coop::explosion_recipe

// coop/dev/prop_health_drill_kit.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the prop health drill and the tape drill
// share: the prop they spawn, resting on the floor, and the game's own non-lethal impact on its physicsImpact component. Game thread.

#pragma once

#include <cstdint>

namespace coop::dev::prop_health_drill_kit {

// A prop whose list_breakableProps row ("beer_c", its CDO name) gives it health 25 and resistance 1: the component's impactDamage takes
// health only for damage over resistance above 1, so a class with no row (prop_box, "drivebox_s": health 0) cannot take a non-lethal hit
// and a class of health 2 or less cannot either.
inline constexpr const wchar_t* kPropPath = L"/Game/objects/prop_beerBottle.prop_beerBottle_C";
inline constexpr float kAheadCm = 150.f;
inline constexpr float kToleranceHp = 0.06f;   // a health rides a word as hundredths

// Printf-shaped line a drill says for a fact it measured, with its own tag and role letter.
using Say = void (*)(const char* fmt, ...);

// The prop spawned on the floor `ahead` cm in front of `anchor`: the floor is traced and the prop stands on the hit, 2 cm up, so it
// settles with no fall (a fall's impact would take health the drill's arithmetic does not count, or break the prop outright). Null,
// with `why`, when it cannot be had.
void* SpawnAt(void* anchor, float ahead, const char*& why);

// A non-lethal impact on `prop`: half its health AS IT READS NOW, as the component's own arithmetic takes it (damage over the
// resistance, gated above 1 and below the health). The health it leaves is `after`. False, with `why`, when the prop's figures do not
// allow one: INVALID only when the health now is below 2.
bool ImpactHalf(void* prop, float& before, float& after, const char*& why, Say say);

// A prop's element id (0 for none), and the live prop an element id names here (null for none).
uint32_t EidOf(void* actor);
void* Copy(uint32_t eid);

}  // namespace coop::dev::prop_health_drill_kit

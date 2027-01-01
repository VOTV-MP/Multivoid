// coop/world/world_actor_hexpillar.cpp -- see coop/world/world_actor_hexpillar.h.

#include "coop/world/world_actor_hexpillar.h"

#include "coop/dev/hexpillar_red.h"  // [dev] red `birth`

#include "ue_wrap/world/hexpillar.h"

#include <cmath>
#include <cstring>

namespace coop::world_actor_hexpillar {

namespace HP = ue_wrap::hexpillar;

bool IsGrowth(float a) { return std::isfinite(a) && a >= -0.01f && a <= 1.1f; }

bool ReadBirth(void* pillar, uint8_t* out) {
    float a = 0.f;
    if (coop::dev::hexpillar_red::Is("birth") || !HP::ReadGrowth(pillar, a)) return false;
    std::memcpy(out, &a, sizeof(a));
    return true;
}

bool SeedBirth(void* pillar, const uint8_t* blob, uint8_t len) {
    if (len != kBirthBytes) return false;
    float a = 0.f;
    std::memcpy(&a, blob, sizeof(a));
    return IsGrowth(a) && HP::WriteGrowth(pillar, a);
}

}  // namespace coop::world_actor_hexpillar

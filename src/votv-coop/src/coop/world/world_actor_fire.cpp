// coop/world/world_actor_fire.cpp -- see coop/world/world_actor_fire.h.

#include "coop/world/world_actor_fire.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <cmath>
#include <cstring>

namespace coop::world_actor_fire {
namespace {

namespace R = ue_wrap::reflection;

constexpr const wchar_t* kFireClass = L"fire_C";

// The bounds of what the game's own spawners make: a bomb bottle's pool is (150, 150, 5) at size 2.5 and rate 0.25, a cigarette's bed fire
// a floor-sized box. A value past these is not one a host copy was made with.
constexpr float kMaxExtent = 5000.0f;
constexpr float kMaxScale = 100.0f;

struct Vars {
    int32_t extent = -1, size = -1, rate = -1;
};

// The fire_C class object, latched at the first name match: a spawn asks for the class of every world actor it sends.
void* g_fireClass = nullptr;

Vars VarsOf(void* actor) {
    static R::InstanceOffset sExtent(L"boxExtent");
    static R::InstanceOffset sSize(L"FireSize");
    static R::InstanceOffset sRate(L"EffectRate");
    return Vars{sExtent.Of(actor), sSize.Of(actor), sRate.Of(actor)};
}

bool Resolved(const Vars& v) { return v.extent >= 0 && v.size >= 0 && v.rate >= 0; }

bool Sane(float v, float max) { return std::isfinite(v) && v >= 0.0f && v <= max; }

}  // namespace

bool IsFireClass(void* cls) {
    if (!cls) return false;
    if (cls == g_fireClass) return true;
    if (!R::NameEquals(R::NameOf(cls), kFireClass)) return false;
    g_fireClass = cls;
    return true;
}

bool ReadBirth(void* actor, uint8_t* out) {
    if (!actor || !IsFireClass(R::ClassOf(actor))) return false;
    const Vars v = VarsOf(actor);
    if (!Resolved(v)) return false;
    const uint8_t* const base = static_cast<const uint8_t*>(actor);
    std::memcpy(out, base + v.extent, 3 * sizeof(float));
    std::memcpy(out + 3 * sizeof(float), base + v.size, sizeof(float));
    std::memcpy(out + 4 * sizeof(float), base + v.rate, sizeof(float));
    return true;
}

bool SeedBirth(void* actor, const uint8_t* blob, uint8_t len) {
    if (!actor || !blob || len != kBirthBytes || !IsFireClass(R::ClassOf(actor))) return false;
    float f[5];
    std::memcpy(f, blob, sizeof(f));
    if (!Sane(f[0], kMaxExtent) || !Sane(f[1], kMaxExtent) || !Sane(f[2], kMaxExtent) || !Sane(f[3], kMaxScale) ||
        !Sane(f[4], kMaxScale))
        return false;
    const Vars v = VarsOf(actor);
    if (!Resolved(v)) return false;
    uint8_t* const base = static_cast<uint8_t*>(actor);
    std::memcpy(base + v.extent, f, 3 * sizeof(float));
    std::memcpy(base + v.size, &f[3], sizeof(float));
    std::memcpy(base + v.rate, &f[4], sizeof(float));
    return true;
}

}  // namespace coop::world_actor_fire

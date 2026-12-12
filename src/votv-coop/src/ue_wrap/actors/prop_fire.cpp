// ue_wrap/actors/prop_fire.cpp -- see ue_wrap/actors/prop_fire.h.

#include "ue_wrap/actors/prop_fire.h"

#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstdint>
#include <cstring>
#include <vector>

namespace ue_wrap::prop {

namespace {

// The offset of `flameBase`, a field prop_C declares and every descendant inherits at that one offset, resolved from prop_C's own
// class (a CachedObjRef, re-found after a world change) and not through an InstanceOffset, which holds one class at a time and
// would re-resolve, and warn, on each change of class along a mixed walk. -1 for an object that is no prop_C descendant (the
// garbage clump is a Prop element and not one), with no lookup and no log.
int32_t FlameBaseOffset(void* prop) {
    static CachedObjRef s_propCls;
    static int32_t s_off = -1;
    if (!prop || !IsDescendantOfProp(prop)) return -1;
    if (!s_propCls.Alive()) {
        s_propCls.Set(object_index::ClassByName(profile::name::PropClass));
        s_off = s_propCls.Raw() ? reflection::FindPropertyOffset(s_propCls.Raw(), L"flameBase") : -1;
        if (s_propCls.Raw() && s_off < 0) UE_LOGW("prop_fire: prop_C declares no 'flameBase'");
    }
    return s_off;
}

}  // namespace

bool PropFlameBaseValid(void* prop) {
    const int32_t off = FlameBaseOffset(prop);
    if (off < 0) return false;
    void* flame = nullptr;
    std::memcpy(&flame, reinterpret_cast<const uint8_t*>(prop) + off, sizeof(flame));
    return flame && reflection::IsLive(flame);
}

namespace {

// The prop's physicsImpact component; null when there is none or it is not live.
void* ImpactComp(void* prop) {
    static reflection::InstanceOffset kImpact{L"physicsImpact"};
    const int32_t off = prop ? kImpact.Of(prop) : -1;
    if (off < 0) return nullptr;
    void* comp = nullptr;
    std::memcpy(&comp, reinterpret_cast<const uint8_t*>(prop) + off, sizeof(comp));
    return comp && reflection::IsLive(comp) ? comp : nullptr;
}

// The address of the prop's physicsImpact component's `health`; null when either is not there.
float* ImpactHealth(void* prop) {
    static reflection::InstanceOffset kHealth{L"health"};
    void* const comp = ImpactComp(prop);
    const int32_t h = comp ? kHealth.Of(comp) : -1;
    return h < 0 ? nullptr : reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(comp) + h);
}

}  // namespace

bool ReadImpactMaxHealth(void* prop, float& out) {
    static int32_t s_data = -1, s_max = -1;
    static bool s_resolved = false;
    void* const comp = ImpactComp(prop);
    if (!comp) return false;
    if (!s_resolved) {
        void* const cls = reflection::ClassOf(comp);
        void* const st = reflection::PropertyInnerStruct(cls, L"damageData");
        s_data = reflection::FindPropertyOffset(cls, L"damageData");
        s_max = st ? reflection::FindPropertyOffsetByPrefix(st, L"health_") : -1;
        s_resolved = true;
        if (s_data < 0 || s_max < 0) UE_LOGW("prop_fire: comp_physicsImpact_C's damageData.health did not resolve (%d+%d)", s_data, s_max);
    }
    if (s_data < 0 || s_max < 0) return false;
    std::memcpy(&out, reinterpret_cast<const uint8_t*>(comp) + s_data + s_max, sizeof(out));
    return true;
}

bool ReadImpactHealth(void* prop, float& out) {
    const float* const p = ImpactHealth(prop);
    if (!p) return false;
    out = *p;
    return true;
}

bool WriteImpactHealth(void* prop, float health) {
    float* const p = ImpactHealth(prop);
    if (!p) return false;
    *p = health;
    return true;
}

bool CallAttemptIgnite(void* prop) {
    void* fn = reflection::FindDispatchFunctionCached(reflection::ClassOf(prop), L"attemptIgnite");
    if (!fn) return false;
    ParamFrame frame(fn);
    return frame.valid() && Call(prop, frame);
}

bool CallIgnite(void* prop, float fuel) {
    void* fn = reflection::FindDispatchFunctionCached(reflection::ClassOf(prop), L"ignite");
    if (!fn) return false;
    ParamFrame frame(fn);
    return frame.valid() && frame.Set(L"fuel", fuel) && Call(prop, frame);
}

bool CallExtinguishFire(void* prop) {
    void* fn = reflection::FindDispatchFunctionCached(reflection::ClassOf(prop), L"extinguishFire");
    if (!fn) return false;
    ParamFrame frame(fn);
    return frame.valid() && Call(prop, frame);
}

namespace {

void* g_torchClass = nullptr;   // prop_torch_C, latched at its first name match

// The torch's own light: it keeps `burning`, a point light and an emitter of its own, and no flame component for long (its `ignite`
// makes one through prop_C's and puts it out a frame later), so its fire is that bool.
bool TorchBurning(void* prop) {
    static reflection::BoolOffset kBurning{L"burning"};
    int32_t byteOff = -1;
    uint8_t mask = 0;
    if (!kBurning.Of(prop, byteOff, mask)) return false;
    return (*(static_cast<const uint8_t*>(prop) + byteOff) & mask) != 0;
}

}  // namespace

bool HasOwnFlame(void* prop) {
    void* const cls = prop ? reflection::ClassOf(prop) : nullptr;
    if (!cls) return false;
    if (cls == g_torchClass) return true;
    if (!reflection::NameEquals(reflection::NameOf(cls), L"prop_torch_C")) return false;
    g_torchClass = cls;
    return true;
}

bool PropBurning(void* prop) {
    if (HasOwnFlame(prop)) return TorchBurning(prop);
    static reflection::BoolOffset kBurning{L"isBurning"};
    const int32_t off = FlameBaseOffset(prop);
    if (off < 0) return false;
    void* flame = nullptr;
    std::memcpy(&flame, reinterpret_cast<const uint8_t*>(prop) + off, sizeof(flame));
    int32_t byteOff = -1;
    uint8_t mask = 0;
    if (!flame || !reflection::IsLive(flame) || !kBurning.Of(flame, byteOff, mask)) return false;
    return (*(static_cast<const uint8_t*>(flame) + byteOff) & mask) != 0;
}

bool IsFlammableComponent(void* obj) {
    void* const cls = obj ? reflection::ClassOf(obj) : nullptr;
    return cls && reflection::NameEquals(reflection::NameOf(cls), L"comp_flammable_C");
}

void* FlammableOwner(void* component) {
    static reflection::InstanceOffset kOwner{L"owner"};
    const int32_t off = component ? kOwner.Of(component) : -1;
    if (off < 0) return nullptr;
    void* owner = nullptr;
    std::memcpy(&owner, static_cast<const uint8_t*>(component) + off, sizeof(owner));
    return owner && reflection::IsLive(owner) ? owner : nullptr;
}

void ForEachBurningObject(void (*visit)(void* ctx, void* actor), void* ctx) {
    static reflection::InstanceOffset kBurningList{L"allBurningObjects"};
    void* const gm = world_singleton::Gamemode();
    const int32_t off = gm ? kBurningList.Of(gm) : -1;
    if (off < 0) return;
    const save_record::Arr list = save_record::ReadArr(gm, off);
    std::vector<void*> actors;
    actors.reserve(static_cast<size_t>(list.num));
    for (int32_t i = 0; i < list.num; ++i) {
        void* a = nullptr;
        std::memcpy(&a, list.data + static_cast<size_t>(i) * sizeof(void*), sizeof(a));
        if (a && save_record::PlausibleObjPtr(a) && reflection::IsLive(a)) actors.push_back(a);
    }
    for (void* a : actors) visit(ctx, a);
}

}  // namespace ue_wrap::prop

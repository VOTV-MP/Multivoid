// ue_wrap/actors/prop_fire.cpp -- see ue_wrap/actors/prop_fire.h.

#include "ue_wrap/actors/prop_fire.h"

#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstdint>
#include <cstring>
#include <vector>

namespace ue_wrap::prop {

bool PropFlameBaseValid(void* prop) {
    static reflection::InstanceOffset kFlameBase{L"flameBase"};
    const int32_t off = kFlameBase.Of(prop);
    if (off < 0) return false;
    void* flame = nullptr;
    std::memcpy(&flame, reinterpret_cast<const uint8_t*>(prop) + off, sizeof(flame));
    return flame && reflection::IsLive(flame);
}

namespace {

// The address of the prop's physicsImpact component's `health`; null when either is not there.
float* ImpactHealth(void* prop) {
    static reflection::InstanceOffset kImpact{L"physicsImpact"};
    static reflection::InstanceOffset kHealth{L"health"};
    const int32_t off = prop ? kImpact.Of(prop) : -1;
    if (off < 0) return nullptr;
    void* comp = nullptr;
    std::memcpy(&comp, reinterpret_cast<const uint8_t*>(prop) + off, sizeof(comp));
    if (!comp || !reflection::IsLive(comp)) return nullptr;
    const int32_t h = kHealth.Of(comp);
    return h < 0 ? nullptr : reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(comp) + h);
}

}  // namespace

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
    static reflection::InstanceOffset kFlameBase{L"flameBase"};
    static reflection::BoolOffset kBurning{L"isBurning"};
    const int32_t off = prop ? kFlameBase.Of(prop) : -1;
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

// ue_wrap/actors/skullzone.cpp -- see ue_wrap/actors/skullzone.h.

#include "ue_wrap/actors/skullzone.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_pawn.h"  // DestroyActor
#include "ue_wrap/world/active_events.h"
#include "ue_wrap/world/votv_lib.h"
#include "ue_wrap/world/world_instances.h"

#include <cstdint>

namespace ue_wrap::skullzone {
namespace {

namespace R = reflection;

bool CallNoArgs(void* zone, const wchar_t* fn) {
    if (!zone || !R::IsLive(zone)) return false;
    ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(zone), fn));
    return f.valid() && Call(zone, f);
}

// An object property of `obj`, by name; null when it is not there.
void* ObjectAt(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    return off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(obj) + off) : nullptr;
}

void Damp(void* component, const wchar_t* fn, float damping) {
    ParamFrame f(component ? R::FindDispatchFunctionCached(R::ClassOf(component), fn) : nullptr);
    if (f.valid() && f.Set<float>(L"InDamping", damping)) Call(component, f);
}

// The live prop_sskull (and subclasses) the zone's Sphere overlaps, into `out`; the count.
int SkullsInSphere(void* zone, void** out, int maxOut) {
    void* const sphere = ObjectAt(zone, L"Sphere");
    void* const cls = R::FindClass(L"prop_sskull_C");
    void* const fn = sphere && cls ? R::FindDispatchFunctionCached(R::ClassOf(sphere), L"GetOverlappingActors") : nullptr;
    if (!fn) return 0;
    ParamFrame f(fn);
    if (!f.valid() || !f.Set<void*>(L"ClassFilter", cls) || !Call(sphere, f)) return 0;
    struct Array { void** data; int32_t num, max; } found{};
    if (!f.GetRaw(L"OverlappingActors", &found, sizeof(found))) return 0;
    int count = 0;
    for (int32_t i = 0; found.data && i < found.num && count < maxOut; ++i)
        if (found.data[i] && R::IsLive(found.data[i])) out[count++] = found.data[i];
    if (found.data) R::EngineFree(found.data);  // the engine allocated the out array
    return count;
}

}  // namespace

void* Find() {
    void* one[1];
    return world_instances::Find(L"skullzone_C", one, 1) > 0 && one[0] && R::IsLive(one[0]) ? one[0] : nullptr;
}

bool IsActive(void* zone) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!zone || !R::FindBoolProperty(R::ClassOf(zone), L"active", off, mask) || off < 0) return false;
    return (static_cast<const uint8_t*>(zone)[off] & mask) != 0;
}

bool PortalOpen(void* zone) {
    const int32_t off = zone ? R::FindPropertyOffset(R::ClassOf(zone), L"eff_hellportal") : -1;
    void* const portal = off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(zone) + off) : nullptr;
    return portal && R::IsLive(portal) && engine::IsComponentVisible(portal);
}

bool CallActivate(void* zone) { return CallNoArgs(zone, L"Activate"); }
bool CallBhole(void* zone) { return CallNoArgs(zone, L"bhole"); }
bool CallSuccIn(void* zone) { return CallNoArgs(zone, L"succIn"); }

int HoldSkulls(void* zone) {
    void* skulls[64];
    const int n = SkullsInSphere(zone, skulls, 64);
    for (int i = 0; i < n; ++i) {
        void* const mesh = ObjectAt(skulls[i], L"StaticMesh");
        Damp(mesh, L"SetLinearDamping", 10.f);
        Damp(mesh, L"SetAngularDamping", 1.f);
        field_io::WriteBoolMember(skulls[i], L"propData", L"heavy_", true);
        field_io::WriteBoolMember(skulls[i], L"propData", L"ignoreInteractions_", true);
    }
    return n;
}

bool SpendRamp(void* zone) { return zone && field_io::WriteFloatProperty(zone, L"al", 1.5f); }

bool EndWithoutReward(void* zone) {
    if (!zone || !R::IsLive(zone)) return false;
    active_events::Senders senders{};
    if (active_events::EnsureResolved() && active_events::ReadSenders(senders))
        for (int32_t i = 0; i < senders.num; ++i)
            if (senders.data[i] == zone) {
                votv_lib::SetEvent(false, false, zone);
                break;
            }
    return engine::DestroyActor(zone);
}

}  // namespace ue_wrap::skullzone

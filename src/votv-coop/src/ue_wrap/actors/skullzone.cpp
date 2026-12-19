// ue_wrap/actors/skullzone.cpp -- see ue_wrap/actors/skullzone.h.

#include "ue_wrap/actors/skullzone.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine_component.h"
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

}  // namespace ue_wrap::skullzone

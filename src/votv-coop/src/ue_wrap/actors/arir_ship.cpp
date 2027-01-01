// ue_wrap/actors/arir_ship.cpp -- see ue_wrap/actors/arir_ship.h.

#include "ue_wrap/actors/arir_ship.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstdint>

namespace ue_wrap::arir_ship {
namespace {

namespace R = reflection;

}  // namespace

void* Find() { return world_singleton::Find(L"arirShipAppear_C"); }

bool ReadVisible(void* ship, bool& out) {
    if (!ship || !R::IsLive(ship)) return false;
    int32_t off = -1;
    uint8_t mask = 0;
    if (!R::FindBoolProperty(R::ClassOf(ship), L"visible", off, mask) || off < 0) return false;
    out = (static_cast<const uint8_t*>(ship)[off] & mask) != 0;
    return true;
}

bool Appear(void* ship) {
    if (!ship || !R::IsLive(ship)) return false;
    ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(ship), L"appear"));
    return f.valid() && f.Set<bool>(L"dir", true) && Call(ship, f);
}

}  // namespace ue_wrap::arir_ship

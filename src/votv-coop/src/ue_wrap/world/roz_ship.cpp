// ue_wrap/world/roz_ship.cpp -- see ue_wrap/world/roz_ship.h.

#include "ue_wrap/world/roz_ship.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <cstdint>
#include <cstring>

namespace ue_wrap::roz_ship {
namespace {

namespace R = ue_wrap::reflection;

bool ReadBool(void* ship, const wchar_t* name, bool& out) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!R::FindBoolProperty(R::ClassOf(ship), name, off, mask) || off < 0) return false;
    out = (static_cast<uint8_t*>(ship)[off] & mask) != 0;
    return true;
}

}  // namespace

bool Read(void* ship, State& out) {
    if (!ship || !R::IsLive(ship)) return false;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(ship), L"windup");
    if (off < 0) return false;
    std::memcpy(&out.windup, static_cast<uint8_t*>(ship) + off, sizeof(out.windup));
    return ReadBool(ship, L"active", out.active) && ReadBool(ship, L"disappeared", out.gone);
}

bool CallSphereEntered(void* ship, void* player) {
    if (!ship || !player || !R::IsLive(ship)) return false;
    ParamFrame f(R::FindDispatchFunctionCached(
        R::ClassOf(ship), L"BndEvt__Sphere_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature"));
    return f.valid() && f.Set<void*>(L"OtherActor", player) && Call(ship, f);
}

}  // namespace ue_wrap::roz_ship

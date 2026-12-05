// ue_wrap/world/dirthole_use.cpp -- see ue_wrap/world/dirthole_use.h.

#include "ue_wrap/world/dirthole_use.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"

#include <cmath>
#include <cstdint>

namespace ue_wrap::dirthole_use {
namespace {

namespace OI = ue_wrap::object_index;
namespace PR = ue_wrap::prop;
namespace R  = ue_wrap::reflection;

constexpr uint8_t kChipTypeDirt = 9;   // garbageClump's chipType the box also fills on

// The body `name` dirthole_C declares, as `hole`'s class dispatches it (the rake's class declares neither), or null.
void* BodyOf(void* hole, const wchar_t* name) {
    if (!hole || !R::IsLive(hole)) return nullptr;
    return R::FindDispatchFunctionCached(R::ClassOf(hole), name);
}

}  // namespace

bool FillsHole(void* actor) {
    if (!actor || !PR::IsGarbageClump(actor)) return false;
    void* const dirtball = OI::ClassByName(L"prop_dirtball_C");
    if (dirtball && PR::WalksToBase(R::ClassOf(actor), dirtball)) return true;
    return PR::GetChipType(actor) == kChipTypeDirt;
}

AtBox ActorAtBox(void* hole, void* actor, float toleranceUU) {
    if (!hole || !actor || !R::IsLive(hole)) return AtBox::Unknown;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(hole), L"Box");
    void* const box = off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const char*>(hole) + off) : nullptr;
    if (!box || !R::IsLive(box)) return AtBox::Unknown;
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(box), L"GetScaledBoxExtent");
    if (!fn) return AtBox::Unknown;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid() || !ue_wrap::Call(box, f)) return AtBox::Unknown;
    const ue_wrap::FVector half = f.Get<ue_wrap::FVector>(L"ReturnValue");
    ue_wrap::FVector centre{}, at{};
    if (!ue_wrap::engine::TryGetComponentLocation(box, centre) || !ue_wrap::engine::TryGetActorLocation(actor, at)) return AtBox::Unknown;
    const float radius = std::sqrt(half.X * half.X + half.Y * half.Y + half.Z * half.Z) + toleranceUU;
    const float dx = at.X - centre.X, dy = at.Y - centre.Y, dz = at.Z - centre.Z;
    return dx * dx + dy * dy + dz * dz <= radius * radius ? AtBox::Inside : AtBox::Outside;
}

bool PlayerUsedOn(void* hole, void* player, void* holdObject) {
    void* const fn = BodyOf(hole, L"playerUsedOn");
    if (!fn || !player) return false;
    ue_wrap::ParamFrame f(fn);
    return f.valid() && f.Set<void*>(L"player", player) && f.Set<void*>(L"holdObject", holdObject) && ue_wrap::Call(hole, f);
}

bool BoxOverlap(void* hole, void* otherActor) {
    void* const fn = BodyOf(hole, L"BndEvt__Box_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature");
    if (!fn || !otherActor) return false;
    ue_wrap::ParamFrame f(fn);
    return f.valid() && f.Set<void*>(L"OtherActor", otherActor) && ue_wrap::Call(hole, f);
}

}  // namespace ue_wrap::dirthole_use

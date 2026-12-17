// coop/dev/prop_health_drill_kit.cpp -- see prop_health_drill_kit.h.

#include "prop_health_drill_kit.h"

#include "coop/element/registry.h"

#include "ue_wrap/actors/prop_fire.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"

#include <cstring>

namespace coop::dev::prop_health_drill_kit {
namespace {

namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace F  = ue_wrap::prop;
namespace EL = coop::element;

constexpr float kTraceUpCm = 50.f, kTraceDownCm = 400.f;   // the floor trace spans this far above and below the anchor
constexpr float kRestLiftCm = 2.f;                         // the prop is set this far above the floor it was found on
constexpr float kMinHealth = 2.f;                          // below this, half the health cannot clear the component's gate

void* ImpactComp(void* prop) {
    static R::InstanceOffset kImpact{L"physicsImpact"};
    const int32_t off = prop ? kImpact.Of(prop) : -1;
    void* comp = nullptr;
    if (off >= 0) std::memcpy(&comp, static_cast<const uint8_t*>(prop) + off, sizeof(comp));
    return comp && R::IsLive(comp) ? comp : nullptr;
}

bool ReadResistance(void* comp, float& out) {
    void* const cls = R::ClassOf(comp);
    const int32_t data = R::FindPropertyOffset(cls, L"damageData");
    void* const st = R::PropertyInnerStruct(cls, L"damageData");
    const int32_t res = st ? R::FindPropertyOffsetByPrefix(st, L"damageResistance_") : -1;
    if (data < 0 || res < 0) return false;
    std::memcpy(&out, static_cast<const uint8_t*>(comp) + data + res, sizeof(out));
    return true;
}

}  // namespace

void* SpawnAt(void* anchor, float ahead, const char*& why) {
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(kPropPath);
    ue_wrap::FVector at{};
    if (!cls || !anchor || !E::TryGetActorLocation(anchor, at)) {
        why = "the prop's class or the anchor's place did not read";
        return nullptr;
    }
    const ue_wrap::FVector fwd = E::GetActorForwardVector(anchor);
    const float x = at.X + fwd.X * ahead, y = at.Y + fwd.Y * ahead;
    ue_wrap::trace::Hit floor;
    if (!ue_wrap::trace::LineHitStatDyn(anchor, {x, y, at.Z + kTraceUpCm}, {x, y, at.Z - kTraceDownCm}, &floor)) {
        why = "the floor trace did not resolve";
        return nullptr;
    }
    if (!floor.blocked) {
        why = "no floor stands ahead of the anchor";
        return nullptr;
    }
    return E::SpawnActor(cls, {x, y, floor.point.Z + kRestLiftCm});
}

bool ImpactHalf(void* prop, float& before, float& after, const char*& why, Say say) {
    void* const comp = ImpactComp(prop);
    float res = 0.f;
    if (!comp || !F::ReadImpactHealth(prop, before) || !ReadResistance(comp, res) || !(res > 0.f)) {
        why = "the prop's physicsImpact component, health or resistance did not read";
        return false;
    }
    float taken = before * 0.5f;
    if (taken <= 1.f) taken = 1.01f;   // at exactly kMinHealth the gate (over 1) needs a hair more than half
    float full = 0.f;
    F::ReadImpactMaxHealth(prop, full);
    say("the prop %ls: max health %.2f, health %.2f, resistance %.2f, impact damage %.2f (takes %.2f)", kPropPath, full, before, res,
        taken * res, taken);
    if (before < kMinHealth) {
        why = "the prop's health is too low for a non-lethal impact";
        return false;
    }
    void* const fn = R::FindDispatchFunction(R::ClassOf(comp), L"impactDamage", nullptr);
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid() || !f.Set<float>(L"damage", taken * res) || !ue_wrap::Call(comp, f)) {
        why = "impactDamage did not run on the prop's component";
        return false;
    }
    if (!F::ReadImpactHealth(prop, after)) {
        why = "the prop's health did not read after the impact";
        return false;
    }
    return true;
}

uint32_t EidOf(void* actor) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(actor);
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

void* Copy(uint32_t eid) { return eid ? EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop) : nullptr; }

}  // namespace coop::dev::prop_health_drill_kit

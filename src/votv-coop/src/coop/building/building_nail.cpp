// coop/building/building_nail.cpp -- see coop/building/building_nail.h.

#include "coop/building/building_nail.h"

#include "coop/element/registry.h"
#include "ue_wrap/actors/nail.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine_attach.h"

#include <cstdint>

namespace coop::building_nail {
namespace {

namespace BS = coop::building_state;
namespace NL = ue_wrap::nail;

// The host element id of `actor`, 0 when it is null or no element.
uint32_t EidOf(void* actor) {
    if (!actor) return 0;
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(actor);
    return coop::element::Registry::IsAllowedHostAllocatedEid(eid) ? eid : 0;
}

}  // namespace

bool SuffixOf(void* nail, BS::NailSuffix& out) {
    out = BS::NailSuffix{};
    void* a = nullptr;
    void* b = nullptr;
    void* parent = nullptr;
    ue_wrap::FVector loc{};
    ue_wrap::FRotator rot{};
    if (!NL::EndActors(nail, a, b) || !ue_wrap::engine::GetAttachParentActor(nail, parent) ||
        !NL::ReadRelativeTransform(nail, loc, rot))
        return false;
    out.eidA = EidOf(a);
    out.eidB = EidOf(b);
    out.parentEid = EidOf(parent);
    out.relLoc[0] = loc.X;
    out.relLoc[1] = loc.Y;
    out.relLoc[2] = loc.Z;
    out.relRot[0] = rot.Pitch;
    out.relRot[1] = rot.Yaw;
    out.relRot[2] = rot.Roll;
    return true;
}

}  // namespace coop::building_nail

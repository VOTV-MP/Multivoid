// coop/building/building_nail.cpp -- see coop/building/building_nail.h.

#include "coop/building/building_nail.h"

#include "coop/building/building_birth.h"  // MarkChanged
#include "coop/building/building_watch.h"
#include "coop/element/registry.h"
#include "ue_wrap/actors/nail.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>

namespace coop::building_nail {
namespace {

namespace BS = coop::building_state;
namespace BW = coop::building_watch;
namespace NL = ue_wrap::nail;
namespace SG = ue_wrap::script_gate;
namespace R  = ue_wrap::reflection;

// The bodies that change a nail's record on the host: the broken delegate and addDamage. nail_C owns both and no subclass
// overrides them.
UE_FACT_FN(kRowAddDamage, "building_nail", L"nail_C", L"addDamage", Declared);
// One literal on one line: the fact-row tools read a row's function name from a single string.
UE_FACT_FN(kRowBroken, "building_nail", L"nail_C", L"BndEvt__PhysicsConstraint_K2Node_ComponentBoundEvent_0_ConstraintBrokenSignature__DelegateSignature", Declared);

constexpr int kTagAddDamage = 0x424E4C32;  // 'BNL2'
constexpr int kTagBroken = 0x424E4C35;

// The host's `broken` body set the flag and moved the attachment to A; addDamage re-traces and may pair or end the nail.
void OnChangePost(const SG::Call& c) { coop::building_birth::MarkChanged(c.object, false); }

void OnAddDamagePost(const SG::Call& c) {
    if (R::IsLive(c.object)) OnChangePost(c);  // a nail that ended in its own addDamage is announced as a destroy
}

BW::Row g_rows[] = {
    {&kRowBroken, kTagBroken, nullptr, &OnChangePost},
    {&kRowAddDamage, kTagAddDamage, nullptr, &OnAddDamagePost},
};
BW::Set g_set{g_rows, sizeof(g_rows) / sizeof(g_rows[0]), "building_nail"};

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

void TickWatches() { BW::Drive(g_set); }

}  // namespace coop::building_nail

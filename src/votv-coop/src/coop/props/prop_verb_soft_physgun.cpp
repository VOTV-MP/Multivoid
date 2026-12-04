// coop/props/prop_verb_soft_physgun.cpp -- the prop verb lane's soft physgun (prop_physgun_soft_C).
//
// 0.9.0n prop_physgun_soft_C: its tick counts its time and at the end turns it into a gravity gun; a microwave's charge does
// too. A shared copy ran both on every machine (each made its own gravity gun); a client refuses them on its world copy (a
// copy in its own hand is its holder's, and its gravity gun that player's birth: the hand-tool frame of
// coop/props/prop_spawn_authoring). No verb and no state: the host's conversion crosses as its own destroy and birth.

#include "prop_verb_internal.h"  // co-located private header

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <iterator>

namespace coop::prop_verb_sync::internal {
namespace {

namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;

// prop_physgun_soft_C: its tick counts its time and at the end turns it into a gravity gun; a microwave's charge does too. A
// shared copy ran both on every machine (each made its own gravity gun); a client refuses them on its world copy (a copy in
// its own hand is its holder's).
UE_FACT_FN(kRowSoftTick, "prop_verb_sync", L"prop_physgun_soft_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowSoftCharge, "prop_verb_sync", L"prop_physgun_soft_C", L"microwaveElec", Declared);
constexpr int kTagSoftTick = 0x50565343, kTagSoftCharge = 0x50565344;  // 'PVS'

bool g_installed = false;
bool g_settled = false;

// CLIENT: a soft physgun in the world is the host's to tick and charge (a copy in this player's hand is its own). A
// charge's refusal is counted, but not the tick's (one a frame).
sg::Verdict OnSoftPhysgunPre(const sg::Call& c) {
    if (!Live() || !c.object) return sg::Verdict::Run;
    const EL::ElementId eid = EL::Registry::Get().EidForActor(c.object);
    const EL::Element* const el = eid != EL::kInvalidId ? EL::Registry::Get().Get(eid) : nullptr;
    if (!el || !el->IsMirror()) return sg::Verdict::Run;
    if (c.tag == kTagSoftCharge) ++CountsRef().refusedHere;
    return sg::Verdict::Cancel;
}

const Watch kWatches[] = {
    {&kRowSoftTick, kTagSoftTick, &OnSoftPhysgunPre, nullptr},
    {&kRowSoftCharge, kTagSoftCharge, &OnSoftPhysgunPre, nullptr},
};

void Install() {
    if (g_installed) return;
    g_installed = true;
    InstallWatches(kWatches, std::size(kWatches), L"the soft physgun");
}

bool Settle() {
    if (g_settled) return true;
    g_settled = SettleWatches(kWatches, std::size(kWatches), L"the soft physgun");
    return g_settled;
}

}  // namespace

const Family kSoftPhysgun{.name = L"the soft physgun", .install = &Install, .settle = &Settle};

}  // namespace coop::prop_verb_sync::internal

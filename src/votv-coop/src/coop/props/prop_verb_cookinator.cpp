// coop/props/prop_verb_cookinator.cpp -- the prop verb lane's cookinator (prop_cookinator_C) and the cooking food it shoots.
//
// 0.9.0n prop_cookinator_C: its shot cooks the cooking food it hits (its `fired`, the food's cookItem: the raw food's end and
// the cooked one's birth). A client's shot at a shared cooking food (prop_cookingFood_C, and its subclasses) is refused on
// its copy and its target asked of the host (op 34), whose copy cooks it, so the cooked food is the host's birth and
// crosses. A food of no element id is the client's own, unshared: its shot runs there. The food keeps no state of the lane:
// the cookinator names it as a target, as far as its shot carries (3000 cm).

#include "prop_verb_internal.h"  // co-located private header

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <iterator>

namespace coop::prop_verb_sync::internal {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

// prop_cookinator_C: its shot cooks the cooking food it hits (its `fired`, the food's cookItem: the raw food's end and the
// cooked one's birth). A client's shot is refused here and its target asked of the host (op 34), whose cook crosses.
UE_FACT_FN(kRowCookinatorFired, "prop_verb_sync", L"prop_cookinator_C", L"fired", Declared);
constexpr int kTagCookinator = 0x50565346;  // 'PVS'

constexpr const wchar_t* kCookingFood = L"prop_cookingFood_C";
constexpr uint8_t kOpCook = 34;
constexpr float kShotReachCm = 3000.f;  // a cookinator shoots: its target stands as far as its shot carries
constexpr int32_t kHitBytes = 0x100;

bool g_installed = false;
bool g_settled = false;

// ---- the family's table entries ----

bool OwnsVerb(uint8_t op) { return op == kOpCook; }
// A cooking food is a prop of no family: the shot names it as a target.
bool Targets(void* prop, uint8_t op) { return op == kOpCook && IsKind(prop, kCookingFood); }
float ReachOf(uint8_t op) { return op == kOpCook ? kShotReachCm : 0.f; }

// HOST: a client's cookinator shot at a cooking food, its sender within the shot's reach of it. No argument.
bool Judge(N::Session& s, uint8_t slot, void* prop, const N::PropVerbAskPayload& p) {
    const uint32_t eid = EidOf(prop);
    if (p.op != kOpCook || !IsKind(prop, kCookingFood) || p.arg[0] || p.arg[1] || p.arg[2]) {
        Refuse(s, slot, eid, Why::BadOp, prop);
        return true;
    }
    // The food's own cook, on the host's copy: the cooked food is the host's birth.
    Run0(prop, L"cookItem");
    ++CountsRef().ran;
    UE_LOGI("prop_verb: HOST slot %u's cookinator shot cooked food eid %u", static_cast<unsigned>(slot), eid);
    return true;
}

// ---- the watch ----

// CLIENT: a cookinator's shot at a shared cooking food is asked of the host, which cooks its own copy.
sg::Verdict OnCookinatorPre(const sg::Call& c) {
    if (!Live() || !c.function || !c.locals) return sg::Verdict::Run;
    const int32_t off = R::FindParamOffset(c.function, L"hit");
    ue_wrap::hit_result::Hit hit{};
    if (off < 0 || !ue_wrap::hit_result::Parse(c.locals + off, kHitBytes, &hit) || !hit.blocking || !hit.actor ||
        !IsKind(hit.actor, kCookingFood))
        return sg::Verdict::Run;
    if (!EidOf(hit.actor)) return sg::Verdict::Run;  // its own, unshared
    return AskOrRun(hit.actor, kOpCook) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

const Watch kWatches[] = {
    {&kRowCookinatorFired, kTagCookinator, &OnCookinatorPre, nullptr},
};

void Install() {
    if (g_installed) return;
    g_installed = true;
    InstallWatches(kWatches, std::size(kWatches), L"the cookinator");
}

bool Settle() {
    if (g_settled) return true;
    g_settled = SettleWatches(kWatches, std::size(kWatches), L"the cookinator");
    return g_settled;
}

}  // namespace

const Family kCookinator{.name = L"the cookinator",
                         .judge = &Judge,
                         .ownsVerb = &OwnsVerb,
                         .targets = &Targets,
                         .reachOf = &ReachOf,
                         .install = &Install,
                         .settle = &Settle};

}  // namespace coop::prop_verb_sync::internal

// coop/props/prop_act_goose.cpp -- the goose family (36) of prop_act's registry: a client's goose plush break, run by the host.
//
// 0.9.0n. A goose plush broken (a throw, a blast) runs its `broken`, which mints 100 Rufus that run in from 150 m out. On a
// client that hundred stood on the breaker's machine alone. Now a client's break of a shared goose is cancelled and asked
// (Apply::HostRun): the host runs `broken` on its copy, the Rufus are host births the NPC lane mirrors to every player
// (npc_world_enum's goose source), and the goose's end is the host's destroy. A goose of no element id is this client's
// own and breaks here. A Rufus mirror's own hard landing (its ImpactDamage) is refused on a client (coop/world/spawn_authority):
// its death is the host's and crosses as the NPC's destroy.

#include "prop_act_kit.h"  // co-located private header

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_judge.h"
#include "coop/props/prop_act_request.h"

#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <optional>
#include <unordered_set>

namespace coop::prop_act_goose {
namespace {

namespace N  = coop::net;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace PF = coop::prop_act_families;
namespace K  = coop::prop_act_kit;
namespace CC = ue_wrap::component_calls;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowGoose, "prop_act_goose", L"prop_goose_C", L"broken", Declared);
constexpr int kTagGoose = 0x504D5704;   // "PMW" 4, its old tag
constexpr uint8_t kOpBreak = 1;
constexpr const wchar_t* kGoose = L"prop_goose_C";
constexpr const char* kDead = "a client's break of a shared goose runs on its own copy alone, and its Rufus stand there";

bool AskOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_port_ask_off);
    return s;
}

uint32_t EidOf(void* prop) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(prop);
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

std::unordered_set<uint32_t> g_broken;   // HOST: the geese a client broke, so a second ask mints no second hundred

// ---- the client's half ----

sg::Verdict PreGoose(const sg::Call& c) {
    EL::ElementId eid = EL::kInvalidId;
    if (!K::IsClient() || AskOff() || !PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) return sg::Verdict::Run;
    K::Ask(c.object, EL::ElementType::Prop, N::PropActFamily::Goose, kOpBreak);
    return sg::Verdict::Cancel;
}

// ---- the host's half ----

std::optional<Tally> Judge(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* prop) {
    if (static_cast<uint8_t>(req.verb[0]) != kOpBreak || !K::ZeroFrom(req.verb, 1)) return Tally::FitFamilyArg;
    if (!K::IsKind(prop, kGoose)) return Tally::FitFamilyArg;
    if (g_broken.count(EidOf(prop))) return Tally::FitFamilyRule;   // broken already
    if (!coop::prop_act_judge::TakeBudget(static_cast<uint8_t>(N::PropActFamily::Goose), slot)) return Tally::FitFamilyBudget;
    return std::nullopt;
}

bool ApplyHostRun(N::Session&, uint8_t slot, const N::PropActRequestPayload&, void* prop) {
    const K::HostRunScope running;
    g_broken.insert(EidOf(prop));
    CC::CallParamlessNamed(prop, L"broken");   // the 100 Rufus are host births; the goose's end is the host's destroy
    UE_LOGI("prop_act_goose: HOST slot %u's goose break of eid %u ran", static_cast<unsigned>(slot), EidOf(prop));
    return true;
}

void OnDisconnect() { g_broken.clear(); }

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {{kRowGoose, kTagGoose, &PreGoose, "goose break", kDead}};

const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::Goose),
    .name = "goose",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::HostRun,
    .watches = kWatches,
    .watchCount = 1,
    .judge = &Judge,
    .onDisconnect = &OnDisconnect,
    .budget = {4.0f, 2.0f},
    .applyHostRun = &ApplyHostRun,
    .reachUU = 5000.0f,    // a goose breaks where a throw or a blast left it, near its breaker
    .ignoresHold = true,   // a break does not take the goose from whoever holds it
    .onReply = &K::OnReply,
};
const PF::Registrar kRegister(kFamily);

}  // namespace
}  // namespace coop::prop_act_goose

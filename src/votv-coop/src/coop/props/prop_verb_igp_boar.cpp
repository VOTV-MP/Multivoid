// coop/props/prop_verb_igp_boar.cpp -- the prop verb lane's IGP (prop_igp_C), gravity gun (prop_gravgun_C), gray boar
// (prop_boarGray_C) and spooky pumpkin (prop_spookyPumpkin_C).
//
// 0.9.0n prop_igp_C and prop_gravgun_C: a running microwave's wave sets the one off and charges the other into a soft
// physgun on every copy; a client refuses both, so the host's blast or conversion is the one that crosses.
// prop_boarGray_C: its tick drives it at its machine's own camera and its sphere's touch punches any player; every copy ran
// both. A client refuses them: the host's boar moves (its pose crosses) and hits.
// prop_spookyPumpkin_C: its take (action 4) counts a pumpkin on the gamemode's Halloween master and ends it. A client's is
// asked of the host (op 32), whose copy runs it with the asker's body. The pumpkin keeps no state of the lane: its end is
// its destroy, which crosses.

#include "prop_verb_internal.h"  // co-located private header

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <iterator>

namespace coop::prop_verb_sync::internal {
namespace {

namespace N  = coop::net;
namespace sg = ue_wrap::script_gate;

// prop_igp_C and prop_gravgun_C: a running microwave's wave sets the one off and charges the other into a soft physgun on
// every copy; a client refuses both, so the host's blast or conversion is the one that crosses.
UE_FACT_FN(kRowIgpMicrowave, "prop_verb_sync", L"prop_igp_C", L"microwave", Declared);
UE_FACT_FN(kRowGravgunCharge, "prop_verb_sync", L"prop_gravgun_C", L"microwaveElec", Declared);
// prop_boarGray_C: its tick drives it at its machine's own camera and its sphere's touch punches any player; every copy ran
// both. A client refuses them: the host's boar moves (its pose crosses) and hits.
UE_FACT_FN(kRowBoarTick, "prop_verb_sync", L"prop_boarGray_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowBoarTouch, "prop_verb_sync", L"prop_boarGray_C",
           L"BndEvt__prop_boarGray_Sphere_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
// prop_spookyPumpkin_C: its take (action 4) counts a pumpkin on the gamemode's Halloween master and ends it. A client's is
// asked of the host (op 32), whose copy runs it with the asker's body.
UE_FACT_FN(kRowPumpkinTake, "prop_verb_sync", L"prop_spookyPumpkin_C", L"actionOptionIndex", Declared);
constexpr int kTagIgpMicrowave = 0x5056533E, kTagGravgunCharge = 0x5056533F, kTagBoarTick = 0x50565340,
              kTagBoarTouch = 0x50565341, kTagPumpkinTake = 0x50565342;  // 'PVS'

constexpr const wchar_t* kPumpkin = L"prop_spookyPumpkin_C";
constexpr uint8_t kOpPumpkin = 32;
constexpr uint8_t kActTake = 4;
constexpr float kReachCm = 400.f;

bool g_installed = false;
bool g_settled = false;

// ---- the family's table entries ----

bool OwnsVerb(uint8_t op) { return op == kOpPumpkin; }
// A spooky pumpkin is a prop of no kind: its take names it as a target.
bool Targets(void* prop, uint8_t op) { return op == kOpPumpkin && IsKind(prop, kPumpkin); }
float ReachOf(uint8_t op) { return op == kOpPumpkin ? kReachCm : 0.f; }

// HOST: a client's take of a spooky pumpkin, its sender in reach of it. No argument.
bool Judge(N::Session& s, uint8_t slot, void* prop, const N::PropVerbAskPayload& p) {
    const uint32_t eid = EidOf(prop);
    if (p.op != kOpPumpkin || !IsKind(prop, kPumpkin) || p.arg[0] || p.arg[1] || p.arg[2]) {
        Refuse(s, slot, eid, Why::BadOp, prop);
        return true;
    }
    // Its own take, as that player's: the Halloween master counts it and the pumpkin ends (its destroy crosses).
    ue_wrap::prop_use::CallActionOptionIndex(prop, BodyOf(slot), nullptr, {}, kActTake, nullptr);
    ++CountsRef().ran;
    UE_LOGI("prop_verb: HOST slot %u's take of spooky pumpkin eid %u ran", static_cast<unsigned>(slot), eid);
    return true;
}

// ---- the watches ----

// CLIENT: an IGP's blast, a gravity gun's charge, a gray boar's drive and punch are the host's. A refusal is counted, but
// not the boar's tick (one a frame).
sg::Verdict OnRefusePre(const sg::Call& c) {
    if (!Live()) return sg::Verdict::Run;
    if (c.tag != kTagBoarTick) ++CountsRef().refusedHere;
    return sg::Verdict::Cancel;
}

// CLIENT: a spooky pumpkin's take is the host's count.
sg::Verdict OnPumpkinTakePre(const sg::Call& c) {
    if (!Live() || !IsKind(c.object, kPumpkin) || ActionOf(c) != kActTake) return sg::Verdict::Run;
    return AskOrRun(c.object, kOpPumpkin) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

const Watch kWatches[] = {
    {&kRowIgpMicrowave, kTagIgpMicrowave, &OnRefusePre, nullptr},
    {&kRowGravgunCharge, kTagGravgunCharge, &OnRefusePre, nullptr},
    {&kRowBoarTick, kTagBoarTick, &OnRefusePre, nullptr},
    {&kRowBoarTouch, kTagBoarTouch, &OnRefusePre, nullptr},
    {&kRowPumpkinTake, kTagPumpkinTake, &OnPumpkinTakePre, nullptr},
};

void Install() {
    if (g_installed) return;
    g_installed = true;
    InstallWatches(kWatches, std::size(kWatches), L"the IGP, the gravity gun, the gray boar and the spooky pumpkin");
}

bool Settle() {
    if (g_settled) return true;
    g_settled = SettleWatches(kWatches, std::size(kWatches), L"the IGP, the gravity gun, the gray boar and the spooky pumpkin");
    return g_settled;
}

}  // namespace

const Family kIgpBoar{.name = L"the IGP, the gravity gun, the gray boar and the spooky pumpkin",
                      .judge = &Judge,
                      .ownsVerb = &OwnsVerb,
                      .targets = &Targets,
                      .reachOf = &ReachOf,
                      .install = &Install,
                      .settle = &Settle};

}  // namespace coop::prop_verb_sync::internal

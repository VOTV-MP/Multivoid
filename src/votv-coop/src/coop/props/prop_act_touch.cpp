// coop/props/prop_act_touch.cpp -- the Touch family (family 30 of prop_act's registry): a client's press on a prop of no state family,
// run by the host; and the bodies of the host's alone that a client's copy never runs.
//
// 0.9.0n. A spatula's right use adds (0, 0, 300) cm/s and a spin of its player's facing times 300 deg/s to what its trace hits; a
// Tio (prop_shitlog_C) counts each hit (addDamage) and past 50 gives a gift; a spooky pumpkin's take (action 4) counts it on the
// gamemode's Halloween master and ends it; a food's `slice` (the kitchen knife's left use) spawns its pieces and destroys it; a safe
// cracked or hacked unlocks and `opened` spawns its loot. Each ran on the machine that did it: the flip moved one copy the host's
// drive put back, the gift, the pieces and the loot stood there alone. Now a client's press is cancelled and asked (Apply::
// HostRun): the host runs it on its copy for the asker's body, inside its feedback scope, and what it makes is its birth. A client's
// copy also runs none of the host's bodies below (a dirty jar's wash, a soft physgun's tick and charge, an IGP's and a gravity
// gun's microwave, a gray boar's drive and punch, a popcorn bag's pops, the time clock's world speed): the host's result crosses as
// its births, destroys and poses. Ported from Ghezra/Multivoid's prop verb lane.

#include "prop_act_kit.h"  // co-located private header

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hit_intent.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_judge.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_run.h"

#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/facts/function_row.h"

#include <optional>
#include <unordered_set>

namespace coop::prop_act_touch {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace PF = coop::prop_act_families;
namespace K  = coop::prop_act_kit;
namespace RU = coop::prop_act_run;
namespace CC = ue_wrap::component_calls;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowSpatula, "prop_act_touch", L"prop_spatula_C", L"playerHandUse_RMB", Declared);
UE_FACT_FN(kRowTioHit, "prop_act_touch", L"prop_shitlog_C", L"addDamage", Declared);
UE_FACT_FN(kRowPumpkin, "prop_act_touch", L"prop_spookyPumpkin_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowSliceFood, "prop_act_touch", L"prop_cookingFood_C", L"slice", Declared);
UE_FACT_FN(kRowSliceSteak, "prop_act_touch", L"prop_cookingFood_rawSteak_C", L"slice", Declared);
UE_FACT_FN(kRowSliceCarrot, "prop_act_touch", L"prop_carrot_C", L"slice", Declared);
UE_FACT_FN(kRowSliceFish, "prop_act_touch", L"prop_fish_C", L"slice", Declared);
UE_FACT_FN(kRowSliceCheese, "prop_act_touch", L"prop_food_cheese_c_C", L"slice", Declared);
UE_FACT_FN(kRowSlicePotato, "prop_act_touch", L"prop_food_potatoCooked_C", L"slice", Declared);
UE_FACT_FN(kRowSlicePotatoH, "prop_act_touch", L"prop_food_potatoCooked_h_C", L"slice", Declared);
UE_FACT_FN(kRowSliceGib, "prop_act_touch", L"prop_bloodGib_C", L"slice", Declared);
UE_FACT_FN(kRowSafeOpened, "prop_act_touch", L"prop_safe_C", L"opened", Declared);
// The bodies of the host's alone.
UE_FACT_FN(kRowJarWater, "prop_act_touch", L"prop_dirtyjar_C", L"enteredTheWater", Declared);
UE_FACT_FN(kRowSoftTick, "prop_act_touch", L"prop_physgun_soft_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowSoftCharge, "prop_act_touch", L"prop_physgun_soft_C", L"microwaveElec", Declared);
UE_FACT_FN(kRowIgpMicrowave, "prop_act_touch", L"prop_igp_C", L"microwave", Declared);
UE_FACT_FN(kRowGravgunCharge, "prop_act_touch", L"prop_gravgun_C", L"microwaveElec", Declared);
UE_FACT_FN(kRowBoarTick, "prop_act_touch", L"prop_boarGray_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowBoarTouch, "prop_act_touch", L"prop_boarGray_C",
           L"BndEvt__prop_boarGray_Sphere_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature", Declared);
UE_FACT_FN(kRowPopcorn, "prop_act_touch", L"prop_popcorn_C", L"microwave", Declared);
UE_FACT_FN(kRowTimeclock, "prop_act_touch", L"prop_timeclock_C", L"playerHandUse_RMB", Declared);
constexpr int kTagBase = 0x504D5400;   // "PMT" + the watch's place

// The ops (verb[0]); none takes an argument.
enum Op : uint8_t { kOpFlip = 1, kOpTio, kOpPumpkin, kOpSlice, kOpSafe, kOpEnd };
constexpr const char* kOpName[] = {"", "spatula flip", "Tio hit", "spooky pumpkin take", "food slice", "safe opening"};
constexpr const wchar_t* kTio = L"prop_shitlog_C";
constexpr const wchar_t* kPumpkin = L"prop_spookyPumpkin_C";
constexpr const wchar_t* kSafe = L"prop_safe_C";
// The classes that declare a `slice` of their own; a class beneath one runs its parent's.
constexpr const wchar_t* kSliceable[] = {L"prop_cookingFood_C", L"prop_carrot_C", L"prop_fish_C", L"prop_food_cheese_c_C",
                                         L"prop_food_potatoCooked_C", L"prop_bloodGib_C", nullptr};
constexpr uint8_t kActTake = 4;
constexpr float kFlipUp = 300.f;     // cm/s added up
constexpr float kFlipSpin = 300.f;   // deg/s added about the asker's facing
constexpr const char* kDead = "a client's press on a prop runs on its own copy alone, unasked, and what it makes stands there alone";
constexpr const char* kGateDead = "a client's copy runs a body that is the host's, and makes or moves what the host's copy made";

bool AskOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_port_ask_off);
    return s;
}
bool GateOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_port_gate_off);
    return s;
}

uint32_t EidOf(void* prop) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(prop);
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

std::unordered_set<uint32_t> g_opened;   // HOST: the safes whose opening a client asked, so a second makes nothing twice

// ---- the client's half ----

// CLIENT: the press asked of the host and cancelled; a prop with no shared element id is this client's own and runs here.
sg::Verdict AskHost(void* prop, uint8_t op) {
    EL::ElementId eid = EL::kInvalidId;
    if (!K::IsClient() || AskOff() || !PF::SharedTarget(prop, EL::ElementType::Prop, eid)) return sg::Verdict::Run;
    const bool ok = K::Ask(prop, EL::ElementType::Prop, N::PropActFamily::Touch, op);
    UE_LOGI("prop_act_touch: CLIENT %s of eid %u asked of the host (ok=%d)", kOpName[op], static_cast<unsigned>(eid), ok ? 1 : 0);
    return sg::Verdict::Cancel;
}

// A spatula's flip of what its player's trace hits.
sg::Verdict PreSpatula(const sg::Call& c) {
    if (!K::IsClient() || !c.locals) return sg::Verdict::Run;
    void* const player = K::ObjectParam(c, L"player");
    ue_wrap::hit_result::Hit hit;
    if (!player || !ue_wrap::hit_result::ReadField(player, L"hitresult", &hit) || !hit.blocking || !hit.actor) return sg::Verdict::Run;
    return AskHost(hit.actor, kOpFlip);
}

// A Tio's hit is the host's to count: this machine's own player's swing plays its knock here and is asked; any other hit on a
// client's copy is the host's copy's to see.
sg::Verdict PreTio(const sg::Call& c) {
    EL::ElementId eid = EL::kInvalidId;
    if (!K::IsClient() || AskOff() || !PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) return sg::Verdict::Run;
    coop::hit_intent::Swing swing;
    if (coop::hit_intent::ReadLocalSwing(c, swing)) {
        CC::Activate(K::Comp(c.object, L"shitlog"), true);
        K::Ask(c.object, EL::ElementType::Prop, N::PropActFamily::Touch, kOpTio);
    }
    return sg::Verdict::Cancel;
}

sg::Verdict PrePumpkin(const sg::Call& c) {
    return K::ActionOf(c) == kActTake ? AskHost(c.object, kOpPumpkin) : sg::Verdict::Run;
}
sg::Verdict PreSlice(const sg::Call& c) { return AskHost(c.object, kOpSlice); }
sg::Verdict PreSafe(const sg::Call& c) { return AskHost(c.object, kOpSafe); }

// CLIENT: a body of the host's alone; a soft physgun in this player's own hand is its own (its gravity gun that player's birth).
sg::Verdict PreHostOnly(const sg::Call& c) {
    return K::IsClient() && !GateOff() && c.object ? sg::Verdict::Cancel : sg::Verdict::Run;
}
sg::Verdict PreSoftPhysgun(const sg::Call& c) {
    EL::ElementId eid = EL::kInvalidId;
    if (!K::IsClient() || GateOff() || !PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) return sg::Verdict::Run;
    return sg::Verdict::Cancel;
}

// ---- the host's half ----

std::optional<Tally> Judge(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* prop) {
    const uint8_t op = static_cast<uint8_t>(req.verb[0]);
    if (op == 0 || op >= kOpEnd || !K::ZeroFrom(req.verb, 1)) return Tally::FitFamilyArg;
    const bool fits = op == kOpFlip      ? prop != nullptr
                    : op == kOpTio       ? K::IsKind(prop, kTio)
                    : op == kOpPumpkin   ? K::IsKind(prop, kPumpkin)
                    : op == kOpSlice     ? K::KindIndex(prop, kSliceable) >= 0
                                         : K::IsKind(prop, kSafe);
    if (!fits) return Tally::FitFamilyArg;
    if (op == kOpSafe && g_opened.count(EidOf(prop))) return Tally::FitFamilyRule;   // opened already
    if (!coop::prop_act_judge::TakeBudget(static_cast<uint8_t>(N::PropActFamily::Touch), slot)) return Tally::FitFamilyBudget;
    return std::nullopt;
}

// The spatula's own flip on the host's copy, about the asker's facing: the host's drive carries the flight to every player.
bool Flip(void* prop, void* body) {
    void* const mesh = K::Comp(prop, L"StaticMesh");
    void* const comp = mesh ? mesh : E::RootComponentOf(prop);
    if (!body || !comp) return false;
    const ue_wrap::FVector fwd = E::GetActorForwardVector(body);
    ue_wrap::ParamFrame lin(R::FindDispatchFunctionCached(R::ClassOf(comp), L"SetPhysicsLinearVelocity"));
    const bool a = lin.valid() && lin.Set<ue_wrap::FVector>(L"NewVel", ue_wrap::FVector{0.f, 0.f, kFlipUp}) &&
                   lin.Set<bool>(L"bAddToCurrent", true) && ue_wrap::Call(comp, lin);
    ue_wrap::ParamFrame ang(R::FindDispatchFunctionCached(R::ClassOf(comp), L"SetPhysicsAngularVelocityInDegrees"));
    const bool b = ang.valid() &&
                   ang.Set<ue_wrap::FVector>(L"NewAngVel", ue_wrap::FVector{fwd.X * kFlipSpin, fwd.Y * kFlipSpin, fwd.Z * kFlipSpin}) &&
                   ang.Set<bool>(L"bAddToCurrent", true) && ue_wrap::Call(comp, ang);
    return a || b;
}

bool ApplyHostRun(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* prop) {
    const K::HostRunScope running;
    const uint8_t op = static_cast<uint8_t>(req.verb[0]);
    void* const body = RU::BodyOf(slot);
    bool ok = false;
    switch (op) {
    case kOpFlip: ok = Flip(prop, body); break;
    case kOpTio: {
        // Its own hit, as that player's swing: its count, and past 50 its gift (a host birth).
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(prop), L"addDamage"));
        ok = f.valid() && f.Set<void*>(L"actor", body) && f.Set<float>(L"damage", 1.f) && ue_wrap::Call(prop, f);
        break;
    }
    case kOpPumpkin:
        // Its own take, as that player's: the Halloween master counts it and the pumpkin ends (its destroy crosses).
        ok = ue_wrap::prop_use::CallActionOptionIndex(prop, body, nullptr, {}, kActTake, nullptr);
        break;
    case kOpSlice: CC::CallParamlessNamed(prop, L"slice"); ok = true; break;   // its pieces host-born, its end the host's destroy
    case kOpSafe:
        // Unlocked and opened once: the loot is the host's births.
        g_opened.insert(EidOf(prop));
        K::SetBool(prop, L"locked", false);
        CC::CallParamlessNamed(prop, L"opened");
        CC::CallParamlessNamed(prop, L"updLock");
        ok = true;
        break;
    default: break;
    }
    UE_LOGI("prop_act_touch: HOST slot %u's %s of eid %u ran (ok=%d)", static_cast<unsigned>(slot), op < kOpEnd ? kOpName[op] : "?",
            EidOf(prop), ok ? 1 : 0);
    return ok;
}

void OnDisconnect() { g_opened.clear(); }

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {
    {kRowSpatula, kTagBase + 0, &PreSpatula, "spatula flip", kDead},
    {kRowTioHit, kTagBase + 1, &PreTio, "Tio hit", kDead},
    {kRowPumpkin, kTagBase + 2, &PrePumpkin, "spooky pumpkin take", kDead},
    {kRowSliceFood, kTagBase + 3, &PreSlice, "food slice", kDead},
    {kRowSliceSteak, kTagBase + 4, &PreSlice, "raw steak slice", kDead},
    {kRowSliceCarrot, kTagBase + 5, &PreSlice, "carrot slice", kDead},
    {kRowSliceFish, kTagBase + 6, &PreSlice, "fish slice", kDead},
    {kRowSliceCheese, kTagBase + 7, &PreSlice, "cheese slice", kDead},
    {kRowSlicePotato, kTagBase + 8, &PreSlice, "potato slice", kDead},
    {kRowSlicePotatoH, kTagBase + 9, &PreSlice, "potato slice", kDead},
    {kRowSliceGib, kTagBase + 10, &PreSlice, "blood gib slice", kDead},
    {kRowSafeOpened, kTagBase + 11, &PreSafe, "safe opening", kDead},
    {kRowJarWater, kTagBase + 12, &PreHostOnly, "dirty jar wash", kGateDead},
    {kRowSoftTick, kTagBase + 13, &PreSoftPhysgun, "soft physgun tick", kGateDead},
    {kRowSoftCharge, kTagBase + 14, &PreSoftPhysgun, "soft physgun charge", kGateDead},
    {kRowIgpMicrowave, kTagBase + 15, &PreHostOnly, "IGP blast", kGateDead},
    {kRowGravgunCharge, kTagBase + 16, &PreHostOnly, "gravity gun charge", kGateDead},
    {kRowBoarTick, kTagBase + 17, &PreHostOnly, "gray boar drive", kGateDead},
    {kRowBoarTouch, kTagBase + 18, &PreHostOnly, "gray boar punch", kGateDead},
    {kRowPopcorn, kTagBase + 19, &PreHostOnly, "popcorn pops", kGateDead},
    {kRowTimeclock, kTagBase + 20, &PreHostOnly, "time clock's world speed", kGateDead},
};

const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::Touch),
    .name = "touch",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::HostRun,
    .watches = kWatches,
    .watchCount = sizeof(kWatches) / sizeof(kWatches[0]),
    .judge = &Judge,
    .onDisconnect = &OnDisconnect,
    .budget = {4.0f, 2.0f},
    .applyHostRun = &ApplyHostRun,
    .reachUU = 400.0f,   // a held tool's or a knife's press lands at the use trace's length past a prop's bounds
    .onReply = &K::OnReply,
};
const PF::Registrar kRegister(kFamily);

}  // namespace
}  // namespace coop::prop_act_touch

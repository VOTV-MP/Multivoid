// coop/props/prop_verb_spatula.cpp -- the prop verb lane's spatula flip.
//
// 0.9.0n prop_spatula_C: its right use (playerHandUse_RMB), on a blocking hit of its player's trace, adds (0, 0, 300) cm/s
// to the hit component's velocity and its player's facing times 300 deg/s to its spin: a flip of what it hits.
//
// A client's push moved only its copy of the body; the host's stood still, and the host's drive put the client's copy
// back. A client's flip of a keyed prop is refused on its copy and asked of the host, which gives its own body the same
// push (300 cm/s up, a spin about the asking player's facing): the host's drive carries the body's flight to every player.
// The flipped prop is any the lane keys, of no family: the flip names it as a target and reads only its body. No state.

#include "prop_verb_internal.h"  // co-located private header

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"  // RootComponentOf: the flipped prop's body
#include "ue_wrap/engine/hit_result.h"     // ReadField: the spatula's target, as its player's trace holds it
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <iterator>

namespace coop::prop_verb_sync::internal {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowSpatulaFlip, "prop_verb_sync", L"prop_spatula_C", L"playerHandUse_RMB", Declared);
constexpr int kTagSpatulaFlip = 0x5056532C;

constexpr uint8_t kOpFlip = 24;
constexpr float kFlipUp = 300.f;    // cm/s added up
constexpr float kFlipSpin = 300.f;  // deg/s added about the asker's facing
constexpr float kReachCm = 400.f;

bool g_installed = false;
bool g_settled = false;

// ---- the family's table entries ----

bool OwnsVerb(uint8_t op) { return op == kOpFlip; }
// Any prop the lane keys: the flip reads only its body.
bool Targets(void* prop, uint8_t op) { return op == kOpFlip && prop; }
float ReachOf(uint8_t) { return kReachCm; }

// HOST: the spatula's own flip, on the host's copy with the asker's facing. It takes no argument.
bool Judge(N::Session& s, uint8_t slot, void* prop, const N::PropVerbAskPayload& p) {
    const uint32_t eid = EidOf(prop);
    if (p.op != kOpFlip || p.arg[0] || p.arg[1] || p.arg[2]) {
        Refuse(s, slot, eid, Why::BadOp, prop);
        return true;
    }
    void* const body = BodyOf(slot);
    void* const mesh = Comp(prop, L"StaticMesh");
    void* const comp = mesh ? mesh : E::RootComponentOf(prop);
    if (!body || !comp) {
        Refuse(s, slot, eid, Why::NotNow, prop);
        return true;
    }
    const ue_wrap::FVector fwd = E::GetActorForwardVector(body);
    ue_wrap::ParamFrame lin(R::FindDispatchFunctionCached(R::ClassOf(comp), L"SetPhysicsLinearVelocity"));
    if (lin.valid() && lin.Set<ue_wrap::FVector>(L"NewVel", ue_wrap::FVector{0.f, 0.f, kFlipUp}) &&
        lin.Set<bool>(L"bAddToCurrent", true))
        ue_wrap::Call(comp, lin);
    ue_wrap::ParamFrame ang(R::FindDispatchFunctionCached(R::ClassOf(comp), L"SetPhysicsAngularVelocityInDegrees"));
    if (ang.valid() &&
        ang.Set<ue_wrap::FVector>(L"NewAngVel", ue_wrap::FVector{fwd.X * kFlipSpin, fwd.Y * kFlipSpin, fwd.Z * kFlipSpin}) &&
        ang.Set<bool>(L"bAddToCurrent", true))
        ue_wrap::Call(comp, ang);
    ++CountsRef().ran;
    UE_LOGI("prop_verb: HOST slot %u's spatula flip of prop eid %u ran", static_cast<unsigned>(slot), eid);
    return true;
}

// ---- the watches ----

// CLIENT: a spatula's flip of a keyed prop is the host's: done here it moved this copy alone, which the rest sync then put
// back. The host flips its own copy with the asker's facing, and every copy follows the host's coast.
sg::Verdict OnSpatulaFlipPre(const sg::Call& c) {
    if (!Live() || !c.locals) return sg::Verdict::Run;
    void* const player = ObjectParam(c, L"player");
    ue_wrap::hit_result::Hit hit;
    if (!player || !ue_wrap::hit_result::ReadField(player, L"hitresult", &hit) || !hit.blocking || !hit.actor)
        return sg::Verdict::Run;
    return AskOrRun(hit.actor, kOpFlip) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

const Watch kWatches[] = {
    {&kRowSpatulaFlip, kTagSpatulaFlip, &OnSpatulaFlipPre, nullptr},
};
constexpr const wchar_t* kName = L"the spatula's flip";

void Install() {
    if (g_installed) return;
    g_installed = true;
    InstallWatches(kWatches, std::size(kWatches), kName);
}

bool Settle() {
    if (!g_settled) g_settled = SettleWatches(kWatches, std::size(kWatches), kName);
    return g_settled;
}

}  // namespace

const Family kSpatula{.name = kName,
                      .judge = &Judge,
                      .ownsVerb = &OwnsVerb,
                      .targets = &Targets,
                      .reachOf = &ReachOf,
                      .install = &Install,
                      .settle = &Settle};

}  // namespace coop::prop_verb_sync::internal

// coop/dev/prop_act_port_drill_curio.cpp -- the curios' arms of the ported families' drill (coop/dev/prop_act_port_drill): their
// verbs, the obelisk wake (the asker walks into its sphere), the tell arm (the host's own player works one), the gate arm
// (a host-only body run on a client's copy) and the curio's part of the join arm. See coop/props/prop_act_curio.

#include "prop_act_port_drill_detail.h"

#include "coop/net/protocol.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

namespace coop::dev::prop_act_port_drill::detail {
namespace {

namespace R = ue_wrap::reflection;
namespace CC = ue_wrap::component_calls;
namespace E = ue_wrap::engine;
namespace RV = coop::rig_verdict;

constexpr uint8_t kCurio = static_cast<uint8_t>(coop::net::PropActFamily::Curio);
constexpr Press kAct = Press::Action, kCall = Press::Call;

void Coal(void* varg) { SeedState(varg, 1, 0); }   // the varg is coal

// An obelisk is awake when its hum plays: the game's own waking activates `obelisk_loop` ten seconds after the walk sphere's overlap.
constexpr float kObeliskAheadUU = 1500.f;   // past the walk sphere's 1000 uu: the host's own player wakes none at the spawn
bool ObeliskAwake(void* obelisk) {
    const int32_t off = obelisk ? R::FindPropertyOffset(R::ClassOf(obelisk), L"obelisk_loop") : -1;
    void* const loop = off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const char*>(obelisk) + off) : nullptr;
    bool active = false;
    return loop && R::IsLive(loop) && CC::IsActive(loop, active) && active;
}

// A verb the host runs for the asker (HostRun) is judged at its run, and the witness's copy at the state the host tells.
const Step kVerbs[] = {
    {"sky piece capture", L"prop_skypiece_C", kCurio, false, kAct, 4, nullptr, nullptr, nullptr, true},
    {"water toy start", L"prop_watoy_C", kCurio, false, kAct, 4, nullptr, nullptr, nullptr, true},
};
// The wake is the asker's walk into the obelisk's sphere, which the game raises its own overlap for; no ask carries it. It is judged
// by its outcome: the host's copy wakes at its puppet's overlap, and the asker's copy and the witness's show it awake, which the
// host's tell at the wake's end brings.
const Step kWake[] = {
    {.what = "obelisk waking", .cls = L"prop_obelisk_C", .family = kCurio, .commit = false, .press = Press::Custom, .action = 0,
     .fn = nullptr, .hold = nullptr, .holdCls = nullptr, .state = false, .seed = &ArmWalkSphere, .outcome = &ObeliskAwake,
     .aheadUU = kObeliskAheadUU},
};
const Step kTell[] = {
    {"host's own sky piece capture", L"prop_skypiece_C", kCurio, false, kAct, 4, nullptr, nullptr, nullptr, true},
};
// A coal varg's water entry turns it back on the host alone: the asker's copy must stay coal.
const Step kGate[] = {
    {"a coal varg's water entry", L"prop_varg_C", kCurio, false, kCall, 0, L"enteredTheWater", nullptr, nullptr, true, nullptr, &Coal},
};
const Step kJoin[] = {
    {"varg", L"prop_varg_C", kCurio, false, kAct, 0, nullptr, nullptr, nullptr, true, nullptr, &Coal},
};

const ArmRegistrar kArms[] = {
    ArmRegistrar(MakeArm("curio", Kind::Verbs, kVerbs)),
    ArmRegistrar(MakeArm("obelisk", Kind::Verbs, kWake)),
    ArmRegistrar(MakeArm("tell", Kind::Tell, kTell)),
    ArmRegistrar(MakeArm("gate", Kind::Gate, kGate)),
    ArmRegistrar(MakeArm("join", Kind::Join, kJoin)),
};

}  // namespace

void ArmWalkSphere(void* obelisk) {
    const int32_t off = obelisk ? R::FindPropertyOffset(R::ClassOf(obelisk), L"walk") : -1;
    void* const walk = off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const char*>(obelisk) + off) : nullptr;
    if (!walk || !R::IsLive(walk)) return Finish(RV::Outcome::Invalid, "the spawned obelisk has no walk sphere to turn on");
    const int before = E::GetComponentCollisionEnabled(walk);
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(walk), L"SetCollisionEnabled"));
    const bool ran = f.valid() && f.Set<uint8_t>(L"NewType", 1) && ue_wrap::Call(walk, f);
    Fact("obelisk spawn: the walk sphere's collision %d -> %d after SetCollisionEnabled(1) (%s)", before, E::GetComponentCollisionEnabled(walk),
         ran ? "ran" : "did not run");
    if (!ran) return Finish(RV::Outcome::Invalid, "the walk sphere's SetCollisionEnabled did not run");
    // And born static, as obelisk_C sets it on each prop it makes (SetBoolPropertyByName "static"): a prop that is not static reads as a loose
    // obelisk, which the curios' state tells. The prop's own init applies it, as setPropProps does.
    const bool stat = SetBoolField(obelisk, L"static", true) && CallNoArgs(obelisk, L"init");
    Fact("obelisk spawn: born static (%s)", stat ? "set and init run" : "could not be set");
    if (!stat) Finish(RV::Outcome::Invalid, "the spawned obelisk could not be made static");
}

}  // namespace coop::dev::prop_act_port_drill::detail

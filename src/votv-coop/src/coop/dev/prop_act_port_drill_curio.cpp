// coop/dev/prop_act_port_drill_curio.cpp -- the curios' arms of the ported families' drill (coop/dev/prop_act_port_drill): their
// verbs, the obelisk wake (the asker walks into its sphere), the tell arm (the host's own player works one), the gate arm
// (a host-only body run on a client's copy) and the curio's part of the join arm. See coop/props/prop_act_curio.

#include "prop_act_port_drill_detail.h"

#include "coop/net/protocol.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

namespace coop::dev::prop_act_port_drill::detail {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;

constexpr uint8_t kCurio = static_cast<uint8_t>(coop::net::PropActFamily::Curio);
constexpr Press kAct = Press::Action, kCall = Press::Call;

void Coal(void* varg) { SeedState(varg, 1, 0); }   // the varg is coal

// An obelisk's walk sphere shuts as the game's own waking begins (walk->SetCollisionEnabled(0), before its 10 s delay): what the
// host's copy leaves once the wake ran for the asker.
constexpr float kObeliskAheadUU = 1500.f;   // past the walk sphere's 1000 uu: the host's own player wakes none at the spawn
bool WalkShut(void* obelisk) {
    const int32_t off = obelisk ? R::FindPropertyOffset(R::ClassOf(obelisk), L"walk") : -1;
    void* const walk = off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const char*>(obelisk) + off) : nullptr;
    return walk && R::IsLive(walk) && E::GetComponentCollisionEnabled(walk) == 0;
}

// A verb the host runs for the asker (HostRun) is judged at its run, and the witness's copy at the state the host tells.
const Step kVerbs[] = {
    {"sky piece capture", L"prop_skypiece_C", kCurio, false, kAct, 4, nullptr, nullptr, nullptr, true},
    {"water toy start", L"prop_watoy_C", kCurio, false, kAct, 4, nullptr, nullptr, nullptr, true},
};
// The wake is the asker's walk into the obelisk's sphere, which the game raises its own overlap for; the host runs the wake for its
// body and the sphere shuts. No state is judged: the awake the host's wake leads to comes 10 s later, by a body no watch tells.
const Step kWake[] = {
    {.what = "obelisk waking", .cls = L"prop_obelisk_C", .family = kCurio, .commit = false, .press = Press::Custom, .action = 0,
     .fn = nullptr, .hold = nullptr, .holdCls = nullptr, .state = false, .holds = &WalkShut, .askFollows = true, .walkAsks = true,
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
}  // namespace coop::dev::prop_act_port_drill::detail

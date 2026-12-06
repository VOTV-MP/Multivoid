// coop/dev/prop_act_port_drill_curio.cpp -- the curios' arms of the ported families' drill (coop/dev/prop_act_port_drill): their
// verbs, the tell arm (the host's own player works one), the gate arm (a host-only body run on a client's copy) and the curio's
// part of the join arm. See coop/props/prop_act_curio.

#include "prop_act_port_drill_detail.h"

#include "coop/net/protocol.h"

namespace coop::dev::prop_act_port_drill::detail {
namespace {

constexpr uint8_t kCurio = static_cast<uint8_t>(coop::net::PropActFamily::Curio);
constexpr Press kAct = Press::Action, kCall = Press::Call;

void Coal(void* varg) { SeedState(varg, 1, 0); }   // the varg is coal

// A verb the host runs for the asker (HostRun) is judged at its run, and the witness's copy at the state the host tells.
const Step kVerbs[] = {
    {"sky piece capture", L"prop_skypiece_C", kCurio, false, kAct, 4, nullptr, nullptr, nullptr, true},
    {"water toy start", L"prop_watoy_C", kCurio, false, kAct, 4, nullptr, nullptr, nullptr, true},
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
    ArmRegistrar(MakeArm("tell", Kind::Tell, kTell)),
    ArmRegistrar(MakeArm("gate", Kind::Gate, kGate)),
    ArmRegistrar(MakeArm("join", Kind::Join, kJoin)),
};

}  // namespace
}  // namespace coop::dev::prop_act_port_drill::detail

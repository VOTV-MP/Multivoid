// coop/dev/prop_act_port_drill_critter.cpp -- the critters' arms of the ported families' drill (coop/dev/prop_act_port_drill):
// their verbs and the critter's part of the join arm. See coop/props/prop_act_critter.

#include "prop_act_port_drill_detail.h"

#include "coop/net/protocol.h"

namespace coop::dev::prop_act_port_drill::detail {
namespace {

constexpr uint8_t kCritter = static_cast<uint8_t>(coop::net::PropActFamily::Critter);
constexpr Press kAct = Press::Action;

void Taken(void* argm) { SeedState(argm, 1, 0); }   // the argm is taken

const Step kVerbs[] = {
    {"duck quack", L"prop_duc_C", kCritter, false, kAct, 4, nullptr, nullptr, nullptr, true},
    {"argm take", L"prop_argm_C", kCritter, false, kAct, 4, nullptr, nullptr, nullptr, true},
};
const Step kJoin[] = {
    {"argm", L"prop_argm_C", kCritter, false, kAct, 0, nullptr, nullptr, nullptr, true, nullptr, &Taken},
};

const ArmRegistrar kArms[] = {
    ArmRegistrar(MakeArm("critter", Kind::Verbs, kVerbs)),
    ArmRegistrar(MakeArm("join", Kind::Join, kJoin)),
};

}  // namespace
}  // namespace coop::dev::prop_act_port_drill::detail

// coop/dev/prop_act_port_drill_hostact.cpp -- the host action family's arm of the ported families' drill
// (coop/dev/prop_act_port_drill): a client's action 4 on a bandage bag, a scuba mask, a toilet roll and a brick stack, each the
// host's run. See coop/props/prop_act_hostact.

#include "prop_act_port_drill_detail.h"

#include "coop/net/protocol.h"

namespace coop::dev::prop_act_port_drill::detail {
namespace {

constexpr uint8_t kHostAction = static_cast<uint8_t>(coop::net::PropActFamily::HostAction);

// HOST seeds: a mask holding a tank of 50 fuel, a roll of 3 sheets, a stack of 3 bricks (the take leaves each standing).
void MaskWithTank(void* p) { SeedState(p, 1, 5000); }
void ThreeLeft(void* p) { SeedState(p, 0, 3); }

const Step kVerbs[] = {
    {"a bandage bag opened", L"prop_bandageBag_C", kHostAction, false, Press::Action, 4, nullptr, nullptr, nullptr, false},
    {"a scuba mask's tank taken off", L"prop_equipment_scuba_C", kHostAction, false, Press::Action, 4, nullptr, nullptr, nullptr,
     true, nullptr, &MaskWithTank},
    {"a sheet torn off a toilet roll", L"prop_toiletPaperRoll_C", kHostAction, false, Press::Action, 4, nullptr, nullptr, nullptr,
     true, nullptr, &ThreeLeft},
    {"a brick taken off a brick stack", L"prop_container_brickstack_C", kHostAction, false, Press::Action, 4, nullptr, nullptr,
     nullptr, true, nullptr, &ThreeLeft},
};

const ArmRegistrar kArms[] = {
    ArmRegistrar(MakeArm("hostact", Kind::Verbs, kVerbs)),
};

}  // namespace
}  // namespace coop::dev::prop_act_port_drill::detail

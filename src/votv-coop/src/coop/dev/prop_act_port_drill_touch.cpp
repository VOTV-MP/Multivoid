// coop/dev/prop_act_port_drill_touch.cpp -- the Touch family's arm of the ported families' drill (coop/dev/prop_act_port_drill):
// presses on props of no state family, each judged at the host's run. See coop/props/prop_act_touch.

#include "prop_act_port_drill_detail.h"

#include "coop/net/protocol.h"

namespace coop::dev::prop_act_port_drill::detail {
namespace {

constexpr uint8_t kTouch = static_cast<uint8_t>(coop::net::PropActFamily::Touch);

const Step kVerbs[] = {
    {"carrot slice", L"prop_carrot_C", kTouch, false, Press::Call, 0, L"slice", nullptr, nullptr, false},
    {"spooky pumpkin take", L"prop_spookyPumpkin_C", kTouch, false, Press::Action, 4, nullptr, nullptr, nullptr, false},
    {"safe opening", L"prop_safe_C", kTouch, false, Press::Call, 0, L"opened", nullptr, nullptr, false},
};

const ArmRegistrar kArms[] = {
    ArmRegistrar(MakeArm("touch", Kind::Verbs, kVerbs)),
};

}  // namespace
}  // namespace coop::dev::prop_act_port_drill::detail

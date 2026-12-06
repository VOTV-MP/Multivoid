// coop/dev/prop_act_port_drill_gadget.cpp -- the gadgets' arms of the ported families' drill (coop/dev/prop_act_port_drill): a
// tripod's turn, a table clock's alarm switch, and the gadget's part of the join arm. See coop/props/prop_act_gadget.

#include "prop_act_port_drill_detail.h"

#include "coop/net/protocol.h"

#include "ue_wrap/core/reflection.h"

namespace coop::dev::prop_act_port_drill::detail {
namespace {

namespace R = ue_wrap::reflection;
constexpr uint8_t kGadget = static_cast<uint8_t>(coop::net::PropActFamily::Gadget);

// A tripod's turn: its x stepped by ten within its clamp, and its own setAngle, as an input step runs it.
bool Turn(void* tripod, uint32_t) {
    const int32_t off = tripod ? R::FindPropertyOffset(R::ClassOf(tripod), L"angle_x") : -1;
    if (off < 0) return false;
    int32_t& x = *reinterpret_cast<int32_t*>(static_cast<char*>(tripod) + off);
    x = x + 10 <= 45 ? x + 10 : x - 10;
    return CallNoArgs(tripod, L"setAngle");
}
void HalfSeven(void* clock) { SeedState(clock, 0, 7 | (30 << 5) | (1 << 11)); }   // set for 7:30

const Step kVerbs[] = {
    {"tripod turn", L"prop_vidcamTripod_C", kGadget, false, Press::Custom, 0, nullptr, nullptr, nullptr, true, &Turn},
    {"clock alarm switch", L"prop_tableclock_C", kGadget, false, Press::Action, 5, nullptr, nullptr, nullptr, true},
};
const Step kJoin[] = {
    {"table clock", L"prop_tableclock_C", kGadget, false, Press::Action, 0, nullptr, nullptr, nullptr, true, nullptr, &HalfSeven},
};

const ArmRegistrar kArms[] = {
    ArmRegistrar(MakeArm("gadget", Kind::Verbs, kVerbs)),
    ArmRegistrar(MakeArm("join", Kind::Join, kJoin)),
};

}  // namespace
}  // namespace coop::dev::prop_act_port_drill::detail

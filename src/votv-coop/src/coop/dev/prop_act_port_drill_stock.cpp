// coop/dev/prop_act_port_drill_stock.cpp -- the stock's arms of the ported families' drill (coop/dev/prop_act_port_drill): its
// presses and the stock's part of the join arm. See coop/props/prop_act_stock.

#include "prop_act_port_drill_detail.h"

#include "coop/net/protocol.h"

namespace coop::dev::prop_act_port_drill::detail {
namespace {

constexpr uint8_t kStock = static_cast<uint8_t>(coop::net::PropActFamily::Stock);

void OpenThree(void* pizza) { SeedState(pizza, static_cast<uint8_t>(1 | (3 << 1)), 3); }   // open, three slices

const Step kVerbs[] = {
    {"pizza lid", L"prop_pizza_C", kStock, false, Press::Action, 10, nullptr, nullptr, nullptr, true},
    // The candle's seconds count down on every copy by its own tick, so the witness's copy is judged by its lit bit alone.
    {"librarian light", L"prop_librarian_C", kStock, false, Press::Call, 0, L"attemptIgnite", nullptr, nullptr, true, nullptr, nullptr,
     1, false},
};
const Step kJoin[] = {
    {"pizza", L"prop_pizza_C", kStock, false, Press::Action, 0, nullptr, nullptr, nullptr, true, nullptr, &OpenThree},
};

const ArmRegistrar kArms[] = {
    ArmRegistrar(MakeArm("stock", Kind::Verbs, kVerbs)),
    ArmRegistrar(MakeArm("join", Kind::Join, kJoin)),
};

}  // namespace
}  // namespace coop::dev::prop_act_port_drill::detail

// coop/dev/prop_act_port_drill_consume.cpp -- the Consume family's arm of the ported families' drill
// (coop/dev/prop_act_port_drill): a client's own uses that spend a count, each judged at the host's commit and on the witness's
// copy. See coop/props/prop_act_consume.

#include "prop_act_port_drill_detail.h"

#include "coop/net/protocol.h"
#include "coop/props/prop_act_state.h"
#include "coop/props/prop_act_stock.h"

namespace coop::dev::prop_act_port_drill::detail {
namespace {

constexpr uint8_t kConsume = static_cast<uint8_t>(coop::net::PropActFamily::Consume);
constexpr Press kAct = Press::Action;

void OpenFour(void* pizza) { SeedState(pizza, static_cast<uint8_t>(1 | (4 << 1)), 4); }   // open, four slices
void TwoDiscs(void* box) {
    const int32_t kinds[2] = {0, 1};
    coop::prop_act_stock::WriteDiscs(box, kinds, 2);
    coop::prop_act_state::Changed(box);
}
void LidOn(void* grill) { SeedState(grill, 2, 4); }   // out, with four coals and its lid

const Step kVerbs[] = {
    {"pumpkin pie slice", L"prop_pumpkinpie_C", kConsume, true, kAct, 4, nullptr, nullptr, nullptr, true},
    {"gamer yogurt open", L"prop_arirGamerYogur_C", kConsume, true, kAct, 4, nullptr, nullptr, nullptr, true},
    {"disc box take", L"prop_discBox_C", kConsume, true, kAct, 7, nullptr, nullptr, nullptr, true, nullptr, &TwoDiscs},
    {"grill lid take", L"prop_bbq_C", kConsume, true, kAct, 7, nullptr, nullptr, nullptr, true, nullptr, &LidOn},
    {"pizza bite", L"prop_pizza_C", kConsume, true, kAct, 4, nullptr, nullptr, nullptr, true, nullptr, &OpenFour},
};

const ArmRegistrar kArms[] = {
    ArmRegistrar(MakeArm("consume", Kind::Verbs, kVerbs)),
};

}  // namespace
}  // namespace coop::dev::prop_act_port_drill::detail

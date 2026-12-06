// coop/dev/prop_act_port_drill_kitchen.cpp -- the kitchen machines' arms of the ported families' drill
// (coop/dev/prop_act_port_drill): the microwave's timer and start and the mini oven's switch and dial; the grill's fire put out and
// lit, an arm of its own (a row of six props runs past the walk's reach); and the microwave's part of the join arm. See
// coop/props/prop_act_kitchen.

#include "prop_act_port_drill_detail.h"

#include "coop/net/protocol.h"

namespace coop::dev::prop_act_port_drill::detail {
namespace {

constexpr uint8_t kKitchen = static_cast<uint8_t>(coop::net::PropActFamily::Kitchen);
constexpr Press kAct = Press::Action;

void Powered(void* microwave) { SetBoolField(microwave, L"powered", true); }   // as a cord would
void Burning(void* grill) { SeedState(grill, 3, 4); }                          // lit, with four coals and its lid
void Out(void* grill) { SeedState(grill, 2, 4); }                              // out, with four coals and its lid
void FourthTime(void* microwave) { SeedState(microwave, 0, 3); }               // set to its fourth time

// An Action step's `fn` is a bool set on the asker's copy before the press: the microwave's power, the mini oven's knob looked at.
const Step kVerbs[] = {
    {"microwave timer", L"prop_microwave_C", kKitchen, false, kAct, 4, nullptr, nullptr, nullptr, true, nullptr, &Powered},
    {"microwave start", L"prop_microwave_C", kKitchen, false, kAct, 8, L"powered", nullptr, nullptr, true, nullptr, &Powered},
    {"mini oven switch", L"prop_minioven_C", kKitchen, false, kAct, 4, L"input_switch", nullptr, nullptr, true},
    {"mini oven dial", L"prop_minioven_C", kKitchen, false, kAct, 4, L"input_temp", nullptr, nullptr, true},
};
const Step kGrill[] = {
    {"grill put out", L"prop_bbq_C", kKitchen, false, kAct, 4, nullptr, nullptr, nullptr, true, nullptr, &Burning},
    {"grill ignite", L"prop_bbq_C", kKitchen, false, Press::Call, 0, L"attemptIgnite", nullptr, nullptr, true, nullptr, &Out},
};
const Step kJoin[] = {
    {"microwave", L"prop_microwave_C", kKitchen, false, kAct, 0, nullptr, nullptr, nullptr, true, nullptr, &FourthTime},
};

const ArmRegistrar kArms[] = {
    ArmRegistrar(MakeArm("kitchen", Kind::Verbs, kVerbs)),
    ArmRegistrar(MakeArm("grill", Kind::Verbs, kGrill)),
    ArmRegistrar(MakeArm("join", Kind::Join, kJoin)),
};

}  // namespace
}  // namespace coop::dev::prop_act_port_drill::detail

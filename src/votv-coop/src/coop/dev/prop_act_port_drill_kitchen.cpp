// coop/dev/prop_act_port_drill_kitchen.cpp -- the kitchen machines' arms of the ported families' drill
// (coop/dev/prop_act_port_drill): the microwave's timer and start and the mini oven's switch and dial; the grill's fire put out and
// lit, an arm of its own (a row of six props runs past the walk's reach); and the microwave's part of the join arm. See
// coop/props/prop_act_kitchen.

#include "prop_act_port_drill_detail.h"

#include "coop/net/protocol.h"

#include "ue_wrap/devices/kitchen.h"

#include <cmath>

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
// A microwave that runs on the host when the joiner comes. It counts down only while `powered` (its loop turns without taking
// time off otherwise), so the host's seconds are held: powered for the game's own start, then not, with the seconds set to 40, which
// is more than 20 and is not the 60 a restart on the joiner's copy would give. The host's word at the judge is its seconds in
// tenths; the joiner's copy must run with them, no less than the host's and at most 3 s more (it took the state earlier).
constexpr float kRunSeconds = 40.f;
constexpr int32_t kBelowTenths = 0, kAboveTenths = 30;

void RunningMicrowave(void* microwave) {
    namespace KM = ue_wrap::kitchen;
    KM::State s;
    SetBoolField(microwave, L"powered", true);   // as a cord would
    if (!KM::ApplyMode(microwave, KM::kModes - 1) || !KM::ApplyActive(microwave, true, kRunSeconds) || !KM::Read(microwave, s) ||
        !s.active || s.doorOpen)
        return Finish(coop::rig_verdict::Outcome::Invalid, "the host's microwave could not be started with its door shut");
    SetBoolField(microwave, L"powered", false);
}
int32_t RemainingTenths(void* microwave) {
    ue_wrap::kitchen::State s;
    return ue_wrap::kitchen::Read(microwave, s) && s.active ? static_cast<int32_t>(std::lround(s.remaining * 10.f)) : 0;
}
bool RunningOnJoiner(void* copy, uint32_t hostWord) {
    ue_wrap::kitchen::State s;
    if (!ue_wrap::kitchen::Read(copy, s) || !s.active) return false;
    const int32_t mine = static_cast<int32_t>(std::lround(s.remaining * 10.f)), host = ValueOf(hostWord);
    return mine >= host - kBelowTenths && mine <= host + kAboveTenths;
}

const Step kJoin[] = {
    {"microwave", L"prop_microwave_C", kKitchen, false, kAct, 0, nullptr, nullptr, nullptr, true, nullptr, &FourthTime},
    {"a running microwave's time", L"prop_microwave_C", kKitchen, false, kAct, 0, nullptr, nullptr, nullptr, false, nullptr,
     &RunningMicrowave, 0xFF, true, &RunningOnJoiner, 1, &RemainingTenths},
};

const ArmRegistrar kArms[] = {
    ArmRegistrar(MakeArm("kitchen", Kind::Verbs, kVerbs)),
    ArmRegistrar(MakeArm("grill", Kind::Verbs, kGrill)),
    ArmRegistrar(MakeArm("join", Kind::Join, kJoin)),
};

}  // namespace
}  // namespace coop::dev::prop_act_port_drill::detail

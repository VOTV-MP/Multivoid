// coop/dev/pc_parts_drill_alone.cpp -- the alone arm: a host with no guest carries the case off and resets the computer, round
// after round, to learn whether the game itself leaves a part off home; see coop/dev/pc_parts_drill.h.

#include "pc_parts_drill_detail.h"

#include "coop/player/players_registry.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/laptop.h"

#include <windows.h>

namespace coop::dev::pc_parts_drill::detail::alone {
namespace {

namespace L  = ue_wrap::laptop;
namespace RV = coop::rig_verdict;

constexpr int kRounds = 16;

enum class Phase : uint8_t { Rest, Carry, Carried, Reset };

Phase    g_phase = Phase::Rest;
uint64_t g_since = 0;
int      g_round = 0;  // the resets judged
Act      g_act;
Rest     g_rest;
ue_wrap::FVector g_home[kParts];

void Enter(Phase p) {
    g_phase = p;
    g_since = ::GetTickCount64();
    g_rest.Restart();
}

void Overdue(const char* what, uint64_t boundMs = BoundMs()) {
    if (g_since == 0) g_since = ::GetTickCount64();
    else if (::GetTickCount64() - g_since > boundMs)
        Finish(RV::Outcome::Invalid, "%s did not come", what);
}

void StartRound() {
    g_act.Begin(Act::Kind::Carry, kCase);
    Enter(Phase::Carry);
}

void TickRest() {
    if (!coop::players::Registry::Get().Local() || !g_rest.Tick())
        return Overdue("the player and the rest of the five in the host's world");
    for (int i = 0; i < kParts; ++i) {
        Part p;
        if (!ReadPart(i, p)) return Finish(RV::Outcome::Invalid, "%ls does not read", L::PartComponent(i));
        g_home[i] = p.at;
    }
    SayMeasure("host");
    StartRound();
}

// The reset has run and the five stand still: a part off home is one answer, every round without one the other.
void JudgeRound() {
    ++g_round;
    char why[200];
    int part = -1;
    float cm = 0.f;
    const bool home = Home(g_home, 0, why, sizeof(why), &part, &cm);
    if (!home && part < 0) return Finish(RV::Outcome::Invalid, "round %d: %s", g_round, why);
    UE_LOGI("pc-parts-drill: alone round %d: %s", g_round, home ? "all five are home" : why);
    if (!home)
        return Finish(RV::Outcome::Pass, "the game alone left %ls %.0f cm from home in round %d", L::PartComponent(part), cm,
                      g_round);
    if (g_round == kRounds)
        return Finish(RV::Outcome::Pass, "%d resets alone, every part rested at home", kRounds);
    StartRound();
}

}  // namespace

void Tick() {
    switch (g_phase) {
    case Phase::Rest:
        return TickRest();
    case Phase::Carry: {
        const Act::State st = g_act.Tick();
        if (st == Act::State::Failed) return Finish(RV::Outcome::Invalid, "the host's carry: %s", g_act.Why());
        if (st != Act::State::Done) return Overdue("the host's carry");
        return Enter(Phase::Carried);
    }
    case Phase::Carried:
        if (!g_rest.Tick()) return Overdue("the rest after the carry", RestMs());
        SaySpeeds("before the reset");
        if (!L::CallResetParts(L::Instance())) return Finish(RV::Outcome::Invalid, "the host's reset did not run");
        SaySpeeds("after the reset");
        return Enter(Phase::Reset);
    case Phase::Reset:
        if (!g_rest.Tick()) return Overdue("the rest after the reset", RestMs());
        return JudgeRound();
    }
}

}  // namespace coop::dev::pc_parts_drill::detail::alone

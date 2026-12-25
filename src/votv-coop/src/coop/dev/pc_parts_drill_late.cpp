// coop/dev/pc_parts_drill_late.cpp -- the late arm's host: before the client joins it carries the keyboard off and takes
// the case into its hand, then has the joiner compare its five; see coop/dev/pc_parts_drill.h.

#include "pc_parts_drill_detail.h"

#include "coop/net/session.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"  // IsLateWindowOpen

#include "ue_wrap/core/log.h"

#include <windows.h>

namespace coop::dev::pc_parts_drill::detail::late {
namespace {

namespace RV = coop::rig_verdict;

constexpr float kMovedCm = 20.f;  // the carry moved the keyboard at least this far

enum class Phase : uint8_t { Rest, Carry, Carried, Hold, WaitJoiner, Settle, WaitJudge };

Phase    g_phase = Phase::Rest;
uint64_t g_since = 0;
bool     g_ready = false;
bool     g_judged = false;
bool     g_same = false;
Act      g_act;
Rest     g_rest;

void Enter(Phase p) {
    g_phase = p;
    g_since = ::GetTickCount64();
    g_rest.Restart();
}

void Overdue(const char* what) {
    if (g_since == 0) g_since = ::GetTickCount64();
    else if (::GetTickCount64() - g_since > BoundMs())
        Finish(RV::Outcome::Invalid, "%s did not come", what);
}

void TickAct(Phase next) {
    const Act::State st = g_act.Tick();
    if (st == Act::State::Failed) Finish(RV::Outcome::Invalid, "the host's staging: %s", g_act.Why());
    else if (st == Act::State::Done) Enter(next);
    else Overdue("the host's act");
}

}  // namespace

void Tick(coop::net::Session& s) {
    switch (g_phase) {
    case Phase::Rest:
        if (!g_rest.Tick()) return Overdue("the rest of the five in the host's world");
        g_act.Begin(Act::Kind::Carry, kKeyboard);
        return Enter(Phase::Carry);
    case Phase::Carry:
        return TickAct(Phase::Carried);
    case Phase::Carried: {
        if (!g_rest.Tick()) return Overdue("the rest after the carry");
        Part p;
        if (!ReadPart(kKeyboard, p) || Cm(p.at, g_act.From()) < kMovedCm)
            return Finish(RV::Outcome::Invalid, "the host's carry did not move the keyboard");
        g_act.Begin(Act::Kind::Hold, kCase);
        return Enter(Phase::Hold);
    }
    case Phase::Hold: {
        TickAct(Phase::WaitJoiner);
        if (g_phase == Phase::WaitJoiner) UE_LOGI("pc-parts-drill: host staged for the late join");
        return;
    }
    case Phase::WaitJoiner:   // the client's launch and join are the rig's to bound
        if (g_ready && s.IsSlotWorldReady(1) && coop::prop_snapshot::IsBracketClosed(1) &&
            !coop::join_window_baseline::IsLateWindowOpen(1))
            Enter(Phase::Settle);
        return;
    case Phase::Settle:
        if (!g_rest.Tick()) return Overdue("the rest of the host's copies with the case in its hand");
        SayMeasure("host");
        if (!SendView(s)) return Finish(RV::Outcome::Invalid, "a part does not read");
        SendWord(s, Word::Judge, static_cast<uint32_t>(Step::Late));
        return Enter(Phase::WaitJudge);
    case Phase::WaitJudge:
        if (!g_judged) return Overdue("the joiner's judgement");
        if (!g_same) return Finish(RV::Outcome::Fail, "the joiner's copies are not the host's");
        return Finish(RV::Outcome::Pass, "the joiner's copies are the host's");
    }
}

void OnWord(Word word, uint32_t arg) {
    if (word == Word::Ready) g_ready = true;
    else if (word == Word::Judged) {
        g_judged = true;
        g_same = (arg & 1) != 0;
    }
}

}  // namespace coop::dev::pc_parts_drill::detail::late

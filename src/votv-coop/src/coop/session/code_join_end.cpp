// coop/session/code_join_end.cpp -- see coop/session/code_join_end.h.

#include "coop/session/code_join_end.h"

#include "ue_wrap/core/log.h"

namespace coop::session_manager {

void CodeJoinEndGate::AddObserver(CodeJoinEndObserver observer) {
    if (!observer) return;
    std::lock_guard<std::mutex> lk(mu_);
    for (int i = 0; i < count_; ++i)
        if (observers_[i] == observer) return;
    if (count_ < kMaxObservers) observers_[count_++] = observer;
}

bool CodeJoinEndGate::End(const CodeJoinEnd& end) {
    if (!armed_.exchange(false)) return false;
    CodeJoinEndObserver told[kMaxObservers];
    int count = 0;
    {
        std::lock_guard<std::mutex> lk(mu_);
        for (; count < count_; ++count) told[count] = observers_[count];
    }
    for (int i = 0; i < count; ++i) told[i](end);
    return true;
}

CodeJoinEndGate& CodeJoinGate() {
    static CodeJoinEndGate gate;
    return gate;
}

CodeJoinEnd CodeJoinEndFor(coop::join_progress::Ending how, coop::net::EndReason code) {
    using coop::join_progress::Ending;
    switch (how) {
    case Ending::Joined:    return {CodeJoinEnding::Joined, coop::net::EndReason::None};
    case Ending::Cancelled: return {CodeJoinEnding::Cancelled, coop::net::EndReason::None};
    case Ending::Refused:   return {CodeJoinEnding::Refused, code};
    case Ending::LinkEnded: return {CodeJoinEnding::LinkEnded, code};
    }
    return {CodeJoinEnding::Cancelled, coop::net::EndReason::None};
}

namespace {

// The selftest's observers: plain functions, as the door takes, each keeping what it was told last and how often.
int          sToldA = 0;
int          sToldB = 0;
CodeJoinEnd  sLastA;
void ObserverA(const CodeJoinEnd& end) { ++sToldA; sLastA = end; }
void ObserverB(const CodeJoinEnd&) { ++sToldB; }
// Each observer counts into its own variable: two functions with one body are folded into one address by the linker (identical
// COMDAT folding), and the gate, which keeps an observer once per address, would see them as one.
int  sToldC = 0;
int  sToldD = 0;
int  sToldE = 0;
void ObserverC(const CodeJoinEnd&) { ++sToldC; }
void ObserverD(const CodeJoinEnd&) { ++sToldD; }
void ObserverE(const CodeJoinEnd&) { ++sToldE; }

}  // namespace

bool RunCodeJoinEndSelftest() {
    static bool ran = false;
    static bool passed = false;
    if (ran) return passed;
    ran = true;
    int total = 0, pass = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("code_join_end selftest: FAIL %s", what);
    };
    using coop::net::EndReason;
    using coop::join_progress::Ending;

    // A join not armed ends nothing: a host or lobby join's end reaches the gate and is dropped.
    {
        sToldA = 0;
        CodeJoinEndGate gate;
        gate.AddObserver(&ObserverA);
        check(!gate.Armed(), "a new gate is not armed");
        check(!gate.End({CodeJoinEnding::Joined, EndReason::None}) && sToldA == 0, "an ending with no join armed is dropped");
    }
    // The once-only rule: the first ending of an armed join is told, the second of the same join is dropped.
    {
        sToldA = 0;
        sLastA = CodeJoinEnd{};
        CodeJoinEndGate gate;
        gate.AddObserver(&ObserverA);
        gate.Arm();
        check(gate.Armed(), "arming is seen");
        check(gate.End({CodeJoinEnding::Refused, EndReason::CodeUnknown}), "the first ending is told");
        check(sToldA == 1 && sLastA.how == CodeJoinEnding::Refused && sLastA.reason == EndReason::CodeUnknown,
              "the first ending reaches the observer whole");
        check(!gate.Armed(), "the first ending takes the arming");
        check(!gate.End({CodeJoinEnding::Cancelled, EndReason::None}) && sToldA == 1,
              "the second ending of the same join is dropped");
        check(sLastA.how == CodeJoinEnding::Refused, "the dropped ending did not overwrite the told one");
        gate.Arm();
        check(gate.End({CodeJoinEnding::Joined, EndReason::None}) && sToldA == 2, "a join armed again ends again");
    }
    // Every ending kind passes the gate as it is, once.
    {
        const CodeJoinEnd kinds[] = {
            {CodeJoinEnding::Joined, EndReason::None},       {CodeJoinEnding::Cancelled, EndReason::None},
            {CodeJoinEnding::OwnGame, EndReason::None},      {CodeJoinEnding::Refused, EndReason::WrongPassword},
            {CodeJoinEnding::LinkEnded, EndReason::LinkLost},
        };
        bool everyKind = true;
        for (const CodeJoinEnd& want : kinds) {
            sToldA = 0;
            CodeJoinEndGate gate;
            gate.AddObserver(&ObserverA);
            gate.Arm();
            const bool told = gate.End(want);
            const bool dropped = !gate.End(want);
            everyKind = everyKind && told && dropped && sToldA == 1 && sLastA.how == want.how && sLastA.reason == want.reason;
        }
        check(everyKind, "each of the five endings is told once, as it is");
    }
    // The observers: each told, a repeat registration ignored, a null refused, the cap held.
    {
        sToldA = 0;
        sToldB = 0;
        CodeJoinEndGate gate;
        gate.AddObserver(&ObserverA);
        gate.AddObserver(&ObserverA);
        gate.AddObserver(&ObserverB);
        gate.AddObserver(nullptr);
        gate.Arm();
        gate.End({CodeJoinEnding::Cancelled, EndReason::None});
        check(sToldA == 1 && sToldB == 1, "two observers are each told once, a repeat registration is ignored");
    }
    {
        sToldA = 0;
        sToldB = 0;
        sToldC = 0;
        sToldD = 0;
        sToldE = 0;
        CodeJoinEndGate gate;
        gate.AddObserver(&ObserverA);
        gate.AddObserver(&ObserverB);
        gate.AddObserver(&ObserverC);
        gate.AddObserver(&ObserverD);
        gate.AddObserver(&ObserverE);   // a fifth distinct function: past the cap
        gate.Arm();
        gate.End({CodeJoinEnding::Joined, EndReason::None});
        check(sToldA == 1 && sToldB == 1 && sToldC == 1 && sToldD == 1 && sToldE == 0,
              "the first four observers are kept and a fifth is not");
    }
    // The map from join_progress's endings: the two that carry a reason keep it, the two that carry none lose any given.
    {
        const CodeJoinEnd joined = CodeJoinEndFor(Ending::Joined, EndReason::Timeout);
        const CodeJoinEnd cancelled = CodeJoinEndFor(Ending::Cancelled, EndReason::Timeout);
        const CodeJoinEnd refused = CodeJoinEndFor(Ending::Refused, EndReason::CodeBusy);
        const CodeJoinEnd link = CodeJoinEndFor(Ending::LinkEnded, EndReason::LinkLost);
        check(joined.how == CodeJoinEnding::Joined && joined.reason == EndReason::None, "Joined maps to Joined, no reason");
        check(cancelled.how == CodeJoinEnding::Cancelled && cancelled.reason == EndReason::None, "Cancelled maps to Cancelled, no reason");
        check(refused.how == CodeJoinEnding::Refused && refused.reason == EndReason::CodeBusy, "Refused keeps its reason");
        check(link.how == CodeJoinEnding::LinkEnded && link.reason == EndReason::LinkLost, "LinkEnded keeps its close");
    }
    passed = pass == total;
    if (passed) UE_LOGI("code_join_end selftest: ALL PASS (%d checks)", total);
    else UE_LOGE("code_join_end selftest: %d/%d checks passed", pass, total);
    return passed;
}

}  // namespace coop::session_manager

// harness/autotest/autotest_hacksaw_two.cpp -- TEST-ONLY: the hacksaw drill's arms of three games (mp.py smoke
// --clients 2): two clients' saws on one desk. See harness/autotest/autotest_hacksaw.cpp for the run lines and what ends them.
//
// `two`: each client aims its saw at the desk and waits. The host then says go and stands: its game thread is held until
// both clients have asked it, so neither client can see the desk go before its own saw has asked. The host serves the two
// asks after it, one after the other: one cut is made, the other saw finds no desk.
//
// `late`: the second client's saw starts a cut too long to complete, then the first client cuts. With the desk gone by the
// host's destroy, the second saw's duration is cut short, so its next tick would complete a cut of a thing that is not
// there: the tick is cancelled and its own timer ends the cut, with no scrap made on that machine.

#include "hacksaw_drill.h"

#include "coop/net/protocol.h"
#include "coop/player/players_registry.h"
#include "coop/props/container_break.h"
#include "coop/props/hacksaw_cut.h"
#include "coop/props/prop_echo_suppress.h"
#include "harness/autotest/meet.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <sstream>
#include <string>

namespace harness::autotest::hacksaw_drill {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace cb = coop::props::container_break;

constexpr float kLateCutSec = 1000.f;   // the second saw's cut: never complete while the drill waits

// Both clients at the desk, the saw of each in its hand and its aim on it. False after a verdict.
bool ArmedAtDesk(int slot, fs::Target& t) {
    std::string text;
    if (!fs::WaitText("picked", text) || !fs::Decode(text, t)) return false;
    if (!fs::Wait("the fixture's copy binds here", fs::kStepSec, [&] { return fs::StillThere(t); })) return false;
    // The desk stands in front of the first client; the second walks to it.
    if (slot != 1 && !meet::WalkToPoint(kTag, t.at, 150.f, "the desk")) {
        fs::Verdict(RV::Outcome::Invalid, "client %d could not walk to the desk", slot);
        return false;
    }
    return TakeSaw(true) && StandsLoose(t);
}

// CLIENT: its slot, said ready to the host. False after a verdict.
bool ClientSlot(int& slot) {
    if (!fs::HostPuppetUp()) return false;
    fs::OnGameThread([&] { slot = coop::players::Registry::Get().LocalPeerId(); });
    PS::Mark(("client_ready_" + std::to_string(slot)).c_str());
    return true;
}

// Both peers' signal of `name`, one per client slot, is there. Any thread.
bool Both(const char* name) {
    std::string s;
    return PS::Peek((std::string(name) + "_1").c_str(), s) && PS::Peek((std::string(name) + "_2").c_str(), s);
}

struct Result {
    std::string outcome;   // done | refused
    int reason = 0;
    Reading at;
};

bool ParseResult(const std::string& s, Result& r) {
    std::istringstream in(s);
    return static_cast<bool>(in >> r.outcome >> r.reason >> r.at.scrap >> r.at.others);
}

}  // namespace

void RunTwoClient() {
    int slot = 0;
    if (!ClientSlot(slot)) return;
    const std::string me = std::to_string(slot);
    fs::Target t;
    std::string text;
    if (!ArmedAtDesk(slot, t)) return;
    const Reading before{ScrapNear(t.at), OthersNear(t)};
    if (!fs::AimAt(t)) return;
    void* copy = nullptr;
    fs::OnGameThread([&] { copy = fs::FindProp(t); });
    const uint32_t asked = cb::AskedCount();
    const uint32_t refused = cb::RefusedAnswerCount();
    const uint32_t done = cb::DoneAnswerCount();
    PS::Mark(("two_armed_" + me).c_str());
    if (!fs::WaitText("two_go", text)) return;
    if (!FireCut(t)) return;
    if (!fs::Wait("the saw asks the host, or ends its cut", fs::kStepSec,
                  [&] { return cb::AskedCount() != asked || SawEnded(); }))
        return;
    if (cb::AskedCount() == asked) {
        fs::Verdict(RV::Outcome::Invalid, "client %d's saw ended its cut before it asked the host", slot);
        return;
    }
    PS::Mark(("two_asked_" + me).c_str());
    if (!fs::Wait("the saw ends its cut", fs::kStepSec, [] { return SawEnded(); })) return;
    if (!fs::Wait("the host's answer", fs::kStepSec,
                  [&] { return cb::DoneAnswerCount() != done || cb::RefusedAnswerCount() != refused; }))
        return;
    const bool wasRefused = cb::RefusedAnswerCount() != refused;
    const int reason = wasRefused ? cb::LastRefusalReason() : 0;
    std::string theirs;
    if (!fs::WaitText("host_result", theirs)) return;
    Reading want, mine;
    if (!Parse(theirs, want)) {
        fs::Verdict(RV::Outcome::Invalid, "the host's reading did not parse");
        return;
    }
    if (!Watch("CLIENT", t, before, copy, &want, mine)) return;
    PS::Mark(("two_result_" + me).c_str(),
             std::string(wasRefused ? "refused " : "done ") + std::to_string(reason) + " " + Show(mine));
    fs::Wait("the host's verdict", fs::kStepSec, [&] { return PS::Peek("host_done", text); });
    UE_LOGI("hacksaw: DONE on client %d (two arm)", slot);
}

void RunTwoHost() {
    if (!fs::HostWorldUp() || !fs::Wait("both clients", 480, [] { return Both("client_ready"); })) return;
    fs::Target t;
    if (!SpawnDesk(t, 1)) return;
    PS::Mark("picked", fs::Encode(t));
    const Reading before{ScrapNear(t.at), OthersNear(t)};
    if (!fs::Wait("both saws aimed", fs::kStepSec, [] { return Both("two_armed"); })) return;
    bool both = false;
    fs::OnGameThread([&] {
        PS::Mark("two_go", "go");
        for (int i = 0; i < 3000 && !both && !fs::Aborted(); ++i) {
            both = Both("two_asked");
            if (!both) ::Sleep(10);
        }
    });
    if (!both) {
        fs::Verdict(RV::Outcome::Invalid, "both saws did not ask while the host stood");
        return;
    }
    Reading mine;
    if (!Watch("HOST", t, before, nullptr, nullptr, mine)) return;
    PS::Mark("host_result", Show(mine));
    std::string first, second;
    if (!fs::WaitText("two_result_1", first) || !fs::WaitText("two_result_2", second)) return;
    Result a, b;
    if (!ParseResult(first, a) || !ParseResult(second, b)) {
        fs::Verdict(RV::Outcome::Invalid, "a client's result did not parse");
        return;
    }
    const Result& won = a.outcome == "done" ? a : b;
    const Result& lost = a.outcome == "done" ? b : a;
    const int guestBorn = GuestBornScrapNear(t.at);
    const bool pass = won.outcome == "done" && lost.outcome == "refused" && lost.reason == coop::net::kContainerBreakNotFound &&
                      mine.scrap >= 1 && guestBorn == 0 && a.at.scrap == mine.scrap && b.at.scrap == mine.scrap &&
                      mine.others == 2 && a.at.others == 2 && b.at.others == 2;
    fs::Verdict(pass ? RV::Outcome::Pass : RV::Outcome::Fail,
                "two saws on one desk: client 1 %s (reason %d), client 2 %s (reason %d); new near it: scrap %d on the host (%d "
                "born of a client), %d and %d on the clients; other props %d, %d and %d",
                a.outcome.c_str(), a.reason, b.outcome.c_str(), b.reason, mine.scrap, guestBorn, a.at.scrap, b.at.scrap,
                mine.others, a.at.others, b.at.others);
    PS::Mark("host_done");
    UE_LOGI("hacksaw: DONE on host (two arm)");
}

// The first client: it cuts the desk while the second saws it.
bool RunLateCutter(const fs::Target& t) {
    const Reading before{ScrapNear(t.at), OthersNear(t)};
    std::string text;
    if (!fs::AimAt(t) || !fs::WaitText("late_sawing", text)) return false;
    void* copy = nullptr;
    fs::OnGameThread([&] { copy = fs::FindProp(t); });
    const uint32_t asked = cb::AskedCount();
    const uint32_t refused = cb::RefusedAnswerCount();
    const uint32_t done = cb::DoneAnswerCount();
    if (!FireCut(t)) return false;
    if (!fs::Wait("the saw asks the host, or ends its cut", fs::kStepSec,
                  [&] { return cb::AskedCount() != asked || SawEnded(); }))
        return false;
    if (cb::AskedCount() == asked) {
        fs::Verdict(RV::Outcome::Invalid, "client 1's saw ended its cut before it asked the host");
        return false;
    }
    if (!fs::Wait("the host's answer", fs::kStepSec,
                  [&] { return cb::DoneAnswerCount() != done || cb::RefusedAnswerCount() != refused; }))
        return false;
    if (cb::RefusedAnswerCount() != refused) {
        fs::Verdict(RV::Outcome::Fail, "the host refused the first cut of the desk (reason %u)", cb::LastRefusalReason());
        return false;
    }
    if (!fs::Wait("the saw ends its cut", fs::kStepSec, [] { return SawEnded(); })) return false;
    std::string theirs;
    if (!fs::WaitText("host_result", theirs)) return false;
    Reading want, mine;
    if (!Parse(theirs, want)) {
        fs::Verdict(RV::Outcome::Invalid, "the host's reading did not parse");
        return false;
    }
    if (!Watch("CLIENT", t, before, copy, &want, mine)) return false;
    PS::Mark("late_result_1", Show(mine));
    return true;
}

// The second client: it saws the desk, never asks, and sees it cut under its saw.
bool RunLateSawer(const fs::Target& t) {
    if (!fs::AimAt(t)) return false;
    void* copy = nullptr;
    int before = 0;
    uint32_t gone = 0;
    const Reading nearby{ScrapNear(t.at), OthersNear(t)};
    const uint32_t asked = cb::AskedCount();
    if (!FireCut(t, kLateCutSec)) return false;
    fs::OnGameThread([&] {
        copy = fs::FindProp(t);
        before = ScrapsNotMirroredHere();
        gone = coop::props::hacksaw_cut::GoneTargetCancels();
    });
    PS::Mark("late_sawing", "go");
    // Polled closely: the saw's own timer (0.8 s) ends a cut whose target is gone, so the duration is cut short in the first
    // task that finds the desk gone, and what this machine made is counted in the task that finds the cut ended.
    bool cutShort = false, ended = false;
    int born = 0;
    uint32_t goneNow = 0;
    for (int i = 0; i < fs::kStepSec * 200 && !ended && !fs::Aborted(); ++i) {
        fs::OnGameThread([&] {
            if (!cutShort && fs::FindProp(t) == nullptr) {
                cutShort = true;
                CompleteOnNextTick();
            }
            if (cutShort && SawEndedHere()) {
                ended = true;
                born = ScrapsNotMirroredHere() - before;
                goneNow = coop::props::hacksaw_cut::GoneTargetCancels();
            }
        });
        if (!ended) ::Sleep(5);
    }
    if (!ended) {
        fs::Verdict(RV::Outcome::Invalid, cutShort ? "client 2's saw did not end its cut after the desk went"
                                                  : "the desk did not go from client 2's world");
        return false;
    }
    if (born > 0) {
        fs::Verdict(RV::Outcome::Fail, "client 2's saw, whose cut was not asked, completed on a desk the first cut had ended and "
                    "made %d scrap of its own", born);
        return false;
    }
    if (goneNow == gone || cb::AskedCount() != asked) {
        fs::Verdict(RV::Outcome::Invalid, "client 2's saw did not meet the gone desk unasked (ticks of a gone target %u, asks %u)",
                    goneNow - gone, cb::AskedCount() - asked);
        return false;
    }
    std::string theirs;
    if (!fs::WaitText("host_result", theirs)) return false;
    Reading want, mine;
    if (!Parse(theirs, want)) {
        fs::Verdict(RV::Outcome::Invalid, "the host's reading did not parse");
        return false;
    }
    if (!Watch("CLIENT", t, nearby, copy, &want, mine)) return false;
    PS::Mark("late_result_2", Show(mine));
    return true;
}

void RunLateClient() {
    int slot = 0;
    if (!ClientSlot(slot)) return;
    fs::Target t;
    if (!ArmedAtDesk(slot, t)) return;
    if (!(slot == 1 ? RunLateCutter(t) : RunLateSawer(t))) return;   // its own verdict is said
    std::string text;
    fs::Wait("the host's verdict", fs::kStepSec, [&] { return PS::Peek("host_done", text); });
    UE_LOGI("hacksaw: DONE on client %d (late arm)", slot);
}

void RunLateHost() {
    if (!fs::HostWorldUp() || !fs::Wait("both clients", 480, [] { return Both("client_ready"); })) return;
    fs::Target t;
    if (!SpawnDesk(t, 1)) return;
    PS::Mark("picked", fs::Encode(t));
    const Reading before{ScrapNear(t.at), OthersNear(t)};
    std::string text;
    if (!fs::WaitText("late_sawing", text)) return;
    Reading mine;
    if (!Watch("HOST", t, before, nullptr, nullptr, mine)) return;
    PS::Mark("host_result", Show(mine));
    std::string first, second;
    if (!fs::WaitText("late_result_1", first) || !fs::WaitText("late_result_2", second)) return;
    Reading a, b;
    if (!Parse(first, a) || !Parse(second, b)) {
        fs::Verdict(RV::Outcome::Invalid, "a client's result did not parse");
        return;
    }
    const int guestBorn = GuestBornScrapNear(t.at);
    const bool pass = guestBorn == 0 && a.scrap == mine.scrap && b.scrap == mine.scrap && mine.others == 2 && a.others == 2 &&
                      b.others == 2;
    fs::Verdict(pass ? RV::Outcome::Pass : RV::Outcome::Fail,
                "one desk cut while a second saw was on it: the second saw made no scrap; new near it: scrap %d on the host (%d "
                "born of a client), %d and %d on the clients; other props %d, %d and %d",
                mine.scrap, guestBorn, a.scrap, b.scrap, mine.others, a.others, b.others);
    PS::Mark("host_done");
    UE_LOGI("hacksaw: DONE on host (late arm)");
}

}  // namespace harness::autotest::hacksaw_drill

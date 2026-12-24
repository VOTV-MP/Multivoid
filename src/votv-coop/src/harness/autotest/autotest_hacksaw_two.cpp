// harness/autotest/autotest_hacksaw_two.cpp -- TEST-ONLY: the hacksaw drill's arm `two`: two clients' saws on one desk,
// three games (mp.py smoke --clients 2). See harness/autotest/autotest_hacksaw.cpp for the run line and what ends it.
//
// Each client aims its saw at the desk and waits. The host then says go and stands: its game thread is held until both
// clients have asked it, so neither client can see the desk go before its own saw has asked. The host serves the two
// asks after it, one after the other: one cut is made, the other saw finds no desk.

#include "hacksaw_drill.h"

#include "coop/net/protocol.h"
#include "coop/player/players_registry.h"
#include "coop/props/container_break.h"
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
    if (!fs::HostPuppetUp()) return;
    int slot = 0;
    fs::OnGameThread([&] { slot = coop::players::Registry::Get().LocalPeerId(); });
    const std::string me = std::to_string(slot);
    PS::Mark(("client_ready_" + me).c_str());
    fs::Target t;
    std::string text;
    if (!fs::WaitText("picked", text) || !fs::Decode(text, t)) return;
    if (!fs::Wait("the fixture's copy binds here", fs::kStepSec, [&] { return fs::StillThere(t); })) return;
    // The desk stands in front of the first client; the second walks to it.
    if (slot != 1 && !meet::WalkToPoint(kTag, t.at, 150.f, "the desk")) {
        fs::Verdict(RV::Outcome::Invalid, "client %d could not walk to the desk", slot);
        return;
    }
    if (!TakeSaw(true)) return;
    const Reading before{ScrapNear(t.at), OthersNear(t)};
    if (!fs::AimAt(t)) return;
    void* copy = nullptr;
    fs::OnGameThread([&] { copy = fs::FindProp(t); });
    const uint32_t asked = cb::AskedCount();
    const uint32_t refused = cb::RefusedAnswerCount();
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

}  // namespace harness::autotest::hacksaw_drill

// harness/autotest/autotest_hacksaw.cpp -- TEST-ONLY: a desk of two discs sawn apart. A client's saw asks the host, which
// makes the whole cut and answers, or refuses. The host says `rig: VERDICT hacksaw PASS|FAIL|INVALID -- <arm>: ...`
// (a peer says its own measured failure at once), every FAIL ends the drill, every wait is an event, a bound says
// INVALID. What ends each arm in FAIL:
//   done     the saw cuts on the client's copy and asks nothing (red: the row hacksaw_request_off), the copy goes by its
//            own act, a scrap is born of a client, the peers count different scraps, or the spill is not once.
//   moving   as `done`, on a desk the host keeps hopping: the saw does not start (red: the row hacksaw_moving_off).
//   refused  the host answers Done to a cut it was to refuse, the desk goes, or the saw does not end its cut.
//   held     a saw's ask for a desk the host holds is not refused, the desk leaves the host's hand or goes, or scrap is
//            born. The guest does not aim: its trace goes through its copy of a prop the host holds, so no guest can aim at
//            one and the host's check is for a race. With the saw in its hand it sends the ask by the lane's own function.
//   late     the second client's saw, whose cut was not asked, completes on a desk the first cut had ended: it makes a
//            scrap of its own (red: the row hacksaw_gone_off) (autotest_hacksaw_two.cpp).
//   two      not one Done and one refusal, more than one set of scraps, or a scrap born of a client
//            (autotest_hacksaw_two.cpp).

#include "harness/autotest.h"

#include "hacksaw_drill.h"

#include "coop/config/config.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/player/players_registry.h"
#include "coop/props/container_break.h"
#include "coop/props/hacksaw_cut.h"
#include "harness/autotest/meet.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cmath>
#include <string>

// How to run each, as mp.py arguments (give every run its own VOTVCOOP_CAN_DIR):
//   VOTVCOOP_RUN_HACKSAW=1 VOTVCOOP_CAN_DIR=<folder> mp.py smoke --done-marker "rig: VERDICT hacksaw PASS" --duration 600
//   done      as above; its red adds  --client-config hacksaw_request_off=1
//   moving    VOTVCOOP_HACKSAW_ARM=moving; its red adds  --client-config hacksaw_moving_off=1
//   refused   VOTVCOOP_HACKSAW_ARM=refused  and  --host-config sawn_refuse_all=1
//   held      VOTVCOOP_HACKSAW_ARM=held
//   two       VOTVCOOP_HACKSAW_ARM=two  and  --clients 2
//   late      VOTVCOOP_HACKSAW_ARM=late  and  --clients 2; its red adds  --client-config hacksaw_gone_off=1
// VOTVCOOP_HACKSAW_WHO=host makes the host saw its own desk (the done arm only): the client counts.

namespace harness::autotest {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace fs = harness::autotest::fixture_stage;
namespace hd = harness::autotest::hacksaw_drill;
namespace cb = coop::props::container_break;

std::string Arm() {
    const std::string arm = coop::config::ReadEnv("VOTVCOOP_HACKSAW_ARM");
    return arm.empty() ? "done" : arm;
}

bool HostActs() { return coop::config::ReadEnv("VOTVCOOP_HACKSAW_WHO") == "host"; }

// The client's saw cut, after the host counted: the saw asks the host (an event), and the host makes it, so the prop goes
// on this copy by the host's destroy; or the host refuses it and the saw ends its cut with the prop whole.
bool ClientCuts(const fs::Target& t, bool expectRefusal) {
    const uint32_t asked = cb::AskedCount();
    const uint32_t refused = cb::RefusedAnswerCount();
    const uint32_t done = cb::DoneAnswerCount();
    const bool moving = Arm() == "moving";
    if (moving && !hd::WaitMoving(t)) return false;
    if (!hd::StartCut(t, moving)) return false;
    int polls = 0;
    if (!fs::Wait("the saw asks the host, or the prop goes, or the saw ends its cut", fs::kStepSec, [&] {
            if (polls++ % 50 == 0) {
                uint32_t calls = 0, cancels = 0;
                fs::OnGameThread([&] {
                    calls = coop::props::hacksaw_cut::TickCalls();
                    cancels = coop::props::hacksaw_cut::TickCancels();
                });
                UE_LOGI("hacksaw: the saw's cut: complete %.2f of its time %.1f s, sawingProp %s, tick enabled=%d, the PRE on its "
                        "ReceiveTick: %u calls, %u cancelled, asked %u", hd::SawFloatNow(L"complete"), hd::SawFloatNow(L"time"),
                        hd::SawEnded() ? "cleared" : "set", hd::TickEnabled(), calls, cancels, cb::AskedCount() - asked);
            }
            return cb::AskedCount() != asked || !fs::StillThere(t) || hd::SawEnded();
        }))
        return false;
    if (cb::AskedCount() == asked) {
        if (fs::StillThere(t))
            fs::Verdict(RV::Outcome::Invalid, "the saw ended its cut of '%ls' before it asked the host (the player's trace left "
                        "the prop, or the saw was released)", t.cls.c_str());
        else
            fs::Verdict(RV::Outcome::Fail, "the client's saw cut '%ls' on its copy and asked the host nothing", t.cls.c_str());
        return false;
    }
    if (!fs::Wait("the host's answer", fs::kStepSec,
                  [&] { return cb::RefusedAnswerCount() != refused || !fs::StillThere(t); }))
        return false;
    const bool refusedNow = cb::RefusedAnswerCount() != refused;
    if (refusedNow && !expectRefusal) {
        fs::Verdict(RV::Outcome::Fail, "the host refused an honest cut of '%ls'", t.cls.c_str());
        return false;
    }
    if (!refusedNow && expectRefusal) {
        fs::Verdict(RV::Outcome::Fail, "the host made the cut of '%ls' that it was to refuse", t.cls.c_str());
        return false;
    }
    // The cut is made: the host's Done has to reach the saw that asked.
    return expectRefusal || fs::Wait("the host's Done", fs::kStepSec, [&] { return cb::DoneAnswerCount() != done; });
}

// CLIENT, the arm `held`: the saw's ask for the desk the host holds, sent by the lane's own function with no aim and no
// cut, and the host's refusal of it. False after a verdict.
bool AsksOfHeld(const fs::Target& t) {
    const uint32_t refused = cb::RefusedAnswerCount();
    const uint32_t done = cb::DoneAnswerCount();
    bool queued = false;
    fs::OnGameThread([&] {
        void* copy = fs::FindProp(t);
        if (!copy) return;
        const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(copy);
        queued = cb::RequestSaw(t.key, eid == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(eid));
    });
    if (!queued) {
        fs::Verdict(RV::Outcome::Invalid, "the saw's ask for the held '%ls' was not queued", t.cls.c_str());
        return false;
    }
    if (!fs::Wait("the host's answer", fs::kStepSec, [&] {
            return cb::RefusedAnswerCount() != refused || cb::DoneAnswerCount() != done || !fs::StillThere(t);
        }))
        return false;
    if (cb::RefusedAnswerCount() == refused) {
        fs::Verdict(RV::Outcome::Fail, "the host made the cut of '%ls' that it was to refuse", t.cls.c_str());
        return false;
    }
    if (!fs::StillThere(t)) {
        fs::Verdict(RV::Outcome::Fail, "the cut the host refused took '%ls' on the client's copy", t.cls.c_str());
        return false;
    }
    if (cb::LastRefusalReason() != coop::net::kContainerBreakNotFound) {
        fs::Verdict(RV::Outcome::Invalid, "the host refused the cut for another reason (%u) than its hold",
                    cb::LastRefusalReason());
        return false;
    }
    return true;
}

void RunClient() {
    if (!fs::HostPuppetUp()) return;
    PS::Mark("client_ready");
    const std::string arm = Arm();
    const bool held = arm == "held", keeps = held || arm == "refused";
    fs::Target t;
    std::string text;
    if (!HostActs() && !held && !hd::TakeSaw(true)) return;
    if (!fs::WaitText("picked", text) || !fs::Decode(text, t)) return;
    if (!fs::Wait("the fixture's copy binds here", fs::kStepSec, [&] { return fs::StillThere(t); })) return;
    if (held) {
        // The host holds the desk: walk to it, then take the saw (the walk empties the hand).
        if (!meet::WalkToPoint(hd::kTag, t.at, 150.f, "the desk the host holds")) {
            fs::Verdict(RV::Outcome::Invalid, "the client could not walk to the desk the host holds");
            return;
        }
        if (!hd::TakeSaw(true)) return;
    }
    void* copy = nullptr;
    fs::OnGameThread([&] {
        copy = fs::FindProp(t);
        ue_wrap::FVector c{};
        const bool read = copy && ue_wrap::engine::TryGetActorLocation(copy, c);
        UE_LOGI("hacksaw: CLIENT's copy of '%ls' key '%ls' is %p at %.0f,%.0f,%.0f (read=%d); the host's is at %.0f,%.0f,%.0f, "
                "%.0f cm apart", t.cls.c_str(), t.key.c_str(), copy, c.X, c.Y, c.Z, read ? 1 : 0, t.at.X, t.at.Y, t.at.Z,
                std::sqrt((c.X - t.at.X) * (c.X - t.at.X) + (c.Y - t.at.Y) * (c.Y - t.at.Y) + (c.Z - t.at.Z) * (c.Z - t.at.Z)));
    });
    const hd::Reading before{hd::ScrapNear(t.at), hd::OthersNear(t)};
    PS::Mark("client_counted");
    if (!HostActs()) {
        if (!fs::Wait("the host counted", fs::kStepSec, [&] { return PS::Peek("host_counted", text); })) return;
        if (!(held ? AsksOfHeld(t) : ClientCuts(t, keeps))) return;
        if (keeps) {
            // `refused`: the refusal is the event, the prop is whole here and the saw's own end of the cut ran.
            if (!held && !fs::StillThere(t)) {
                fs::Verdict(RV::Outcome::Fail, "the cut the host refused took '%ls' on the client's copy", t.cls.c_str());
                return;
            }
            if (!held && !hd::SawEnded()) {
                fs::Verdict(RV::Outcome::Fail, "the saw did not end its cut after the host's refusal of '%ls'", t.cls.c_str());
                return;
            }
            PS::Mark("client_refused_ok");
            fs::Wait("the host's verdict", fs::kStepSec, [&] { return PS::Peek("host_done", text); });
            UE_LOGI("hacksaw: DONE on client (%s arm)", arm.c_str());
            return;
        }
        if (!fs::Wait("the saw ends its cut", fs::kStepSec, [] { return hd::SawEnded(); })) return;
    }
    std::string theirs;
    if (!fs::WaitText("host_result", theirs)) return;
    hd::Reading want, mine;
    if (!hd::Parse(theirs, want)) {
        fs::Verdict(RV::Outcome::Invalid, "the host's reading did not parse");
        return;
    }
    if (!hd::Watch("CLIENT", t, before, copy, &want, mine)) return;
    PS::Mark("client_result", hd::Show(mine));
    fs::Wait("the host's verdict", fs::kStepSec, [&] { return PS::Peek("host_done", text); });
    UE_LOGI("hacksaw: DONE on client");
}

void RunHost() {
    if (!fs::HostWorldUp() || !fs::Wait("the client", 480, [] { std::string s; return PS::Peek("client_ready", s); })) return;
    const std::string arm = Arm();
    const bool held = arm == "held", keeps = held || arm == "refused";
    fs::Target t;
    std::string text;
    if (HostActs() && !hd::TakeSaw(false)) return;
    if (!hd::SpawnDesk(t, HostActs() || held ? 0 : 1)) return;
    if (held && !fs::HostTakes(t)) return;
    PS::Mark("picked", fs::Encode(t));
    const hd::Reading before{hd::ScrapNear(t.at), hd::OthersNear(t)};
    PS::Mark("host_counted");
    if (HostActs()) {
        if (!fs::Wait("the client counted", fs::kStepSec, [] { std::string s; return PS::Peek("client_counted", s); })) return;
        if (!hd::StartCut(t)) return;
    } else if (keeps) {
        // The client reports the refusal it was answered; the desk stands on this copy too.
        if (!fs::WaitText("client_refused_ok", text)) return;
        const bool whole = fs::StillThere(t);
        const bool inHand = !held || fs::HostHolds(t);
        const int born = hd::ScrapNear(t.at) - before.scrap;
        fs::Verdict(whole && inHand && born == 0 ? RV::Outcome::Pass : RV::Outcome::Fail,
                    "the host refused the client's cut of '%ls': %s; on the host the desk is %s%s, %d scrap born", t.cls.c_str(),
                    held ? "asked while the host held it" : "the saw ended its cut", whole ? "whole" : "gone",
                    held ? (inHand ? " and in its hand" : " and out of its hand") : "", born);
        PS::Mark("host_done");
        UE_LOGI("hacksaw: DONE on host (%s arm)", arm.c_str());
        return;
    }
    if (arm == "moving" && !hd::KeepMoving(t)) return;
    hd::Reading mine;
    if (!hd::Watch("HOST", t, before, nullptr, nullptr, mine)) return;
    PS::Mark("host_result", hd::Show(mine));
    std::string theirs;
    if (!fs::WaitText("client_result", theirs)) return;
    hd::Reading cl;
    if (!hd::Parse(theirs, cl)) {
        fs::Verdict(RV::Outcome::Invalid, "the client's reading did not parse");
        return;
    }
    const int guestBorn = hd::GuestBornScrapNear(t.at);
    const bool pass = mine.scrap >= 1 && guestBorn == 0 && mine.scrap == cl.scrap && mine.others == 2 && cl.others == 2;
    fs::Verdict(pass ? RV::Outcome::Pass : RV::Outcome::Fail,
                "the %s sawed '%ls': the prop is gone on both peers; new near it on the host: scrap %d (%d born of a client), "
                "other props %d; on the client: scrap %d, other props %d",
                HostActs() ? "host" : "client", t.cls.c_str(), mine.scrap, guestBorn, mine.others, cl.scrap, cl.others);
    PS::Mark("host_done");
    UE_LOGI("hacksaw: DONE on host");
}

}  // namespace

DWORD WINAPI HacksawThread(LPVOID /*arg*/) {
    if (!PS::Begin(hd::kTag)) return 0;
    static const std::string s_arm = Arm();
    fs::Begin(hd::kTag, s_arm.c_str());
    if (s_arm == "two") {
        if (IsClientRole()) hd::RunTwoClient();
        else hd::RunTwoHost();
    } else if (s_arm == "late") {
        if (IsClientRole()) hd::RunLateClient();
        else hd::RunLateHost();
    } else if (s_arm != "done" && s_arm != "moving" && s_arm != "refused" && s_arm != "held") {
        fs::Verdict(RV::Outcome::Invalid, "VOTVCOOP_HACKSAW_ARM names no arm");
    } else if (IsClientRole()) {
        RunClient();
    } else {
        RunHost();
    }
    return 0;
}

}  // namespace harness::autotest

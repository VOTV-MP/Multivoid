// harness/autotest/autotest_churn_pour.cpp -- TEST-ONLY: the butter churn drill's pour, nohand and far arms (the churn,
// take, return and race arms: autotest_churn.cpp). A verdict is decided by an event; a bound passing with none is INVALID.
//   pour    The client's hand takes a carton of milk (the hand's own pick: drill_hand) and it presses the churn's pour
//         where it stands: asked, granted, the copy's own playerUsedOn runs and the carton is gone, the commit is 1 and the
//         host's milk-100 state lands. FAIL at a carton that is still in the hand when the host's reply has closed the ask, or
//         at a state that never changes the milk. `rig: VERDICT churn-pour`.
//   nohand  With an empty hand the client forges a pour request: the churn family's judge refuses it for the carton, and the host's
//         milk stays. Red churn_pour_nohand (the host checks neither the hand nor the spend): the pour is granted, the client's
//         forged commit of 1 (sent only after a grant) pours, and the drill FAILS when the host's milk rises. `rig: VERDICT churn-nohand`.
//   far     The client walks to a navmesh point past the judge's reach of the churn and forges a crank request there: refused
//         for reach, and the host's speed stays. Red prop_act_reach_off: the crank runs and the drill FAILS at the host's
//         speed rising. `rig: VERDICT churn-far`.

#include "harness/autotest.h"
#include "disc_drills.h"      // co-located private headers (src tree, not include/)
#include "gt_wait.h"
#include "autotest_churn_detail.h"
#include "harness/autotest/meet.h"
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/dev/drill_hand.h"
#include "coop/player/players_registry.h"
#include "coop/net/protocol.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_act_churn.h"
#include "coop/props/prop_act_host.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_state.h"
#include "ue_wrap/actors/miner.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_nav.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <string>

namespace harness::autotest::churn_drill {

namespace E  = ue_wrap::engine;
namespace M  = ue_wrap::miner;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace CH = coop::prop_act_churn;
namespace AH = coop::prop_act_host;
namespace AS = coop::prop_act_state;
namespace RQ = coop::prop_act_request;
using disc_drill::OnGameThread;

namespace {

constexpr const wchar_t* kCartonHold = L"milk_n";
constexpr const wchar_t* kCartonClass = L"prop_snack_milk_C";
constexpr float kPouredMilk = 99.f;  // the host's state of a poured churn reads 100

float Dist3(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// What the local hand holds: the hold slot's name and its actor.
struct Hand {
    bool ok = false;
    bool carton = false;  // the name is the carton's and an actor stands behind it
    void* actor = nullptr;
};
Hand ReadHand() {
    Hand h;
    void* const player = coop::players::Registry::Get().Local();
    std::wstring name;
    void* actor = nullptr;
    if (!player || !M::ReadHold(player, name, actor)) return h;
    h.ok = true;
    h.carton = _wcsicmp(name.c_str(), kCartonHold) == 0 && actor != nullptr;
    h.actor = actor;
    return h;
}

// The state engine's write of a level onto the pour's copy: the event the milk is judged at (the replay's own body had set it already).
void* g_levelProp = nullptr;
uint32_t g_levelWrites = 0;
void OnLevelWrite(void* prop, uint8_t kind, const uint8_t*, uint8_t, bool) {
    if (prop == g_levelProp && kind == CH::kLevelKind) ++g_levelWrites;
}
struct LevelWriteScope {
    ~LevelWriteScope() {
        OnGameThread([] {
            AS::dev::SetOnWrite(nullptr);
            g_levelProp = nullptr;
        });
    }
};

}  // namespace

// ---- pour ----

void RunPourHost() {
    uint32_t eid = 0;
    if (!HostStart(kTagPour, eid)) return;
    CH::Counts c0;
    OnGameThread([&] { c0 = CH::Read(); });
    PS::Mark("go");
    std::string text;
    if (!Await(kTagPour, "done", kStepSec, text)) return;
    CH::Counts c1;
    Churn host;
    OnGameThread([&] {
        c1 = CH::Read();
        host = ReadChurn(ChurnOf(eid));
    });
    if (c1.poured - c0.poured != 1 || host.milk < kPouredMilk) {
        Decide(kTagPour, RV::Outcome::Fail, "the host's churn reads milk %.1f after %u committed pours (wanted 100 and 1; aborted %u)",
               host.milk, c1.poured - c0.poured, c1.notPoured - c0.notPoured);
        return;
    }
    Decide(kTagPour, RV::Outcome::Pass, "the pour was granted once, ran on the client's copy and was committed; the host's churn holds milk %.0f: %s",
           host.milk, text.c_str());
    UE_LOGI("churn-drill: POUR DONE on host");
}

void RunPourClient() {
    uint32_t eid = 0;
    if (!ClientStart(kTagPour, true, eid)) return;
    std::string text;
    if (!Await(kTagPour, "go", kStepSec, text)) return;
    bool took = false;
    Hand h0;
    ue_wrap::CachedObjRef cartonRef;
    OnGameThread([&] {
        took = coop::dev::drill_hand::TakeIntoHandNow(kCartonHold, kCartonClass);
        h0 = ReadHand();
        if (h0.carton) cartonRef.Set(h0.actor);
    });
    if (!took || !h0.carton) {
        Decide(kTagPour, RV::Outcome::Invalid, "the client's hand could not take a carton of milk (took=%d, carton in the hand=%d)", took ? 1 : 0,
               h0.carton ? 1 : 0);
        return;
    }
    CH::Counts c0, c1;
    const LevelWriteScope levelScope;
    bool ran = false;
    OnGameThread([&] {
        c0 = CH::Read();
        g_levelProp = ChurnOf(eid);
        g_levelWrites = 0;
        AS::dev::SetOnWrite(&OnLevelWrite);
        void* const copy = ChurnOf(eid);
        ran = copy && PressUsedOn(copy);
        c1 = CH::Read();
    });
    if (!ran || c1.askedPour - c0.askedPour != 1) {
        Decide(kTagPour, RV::Outcome::Invalid, "the pour could not be pressed on the copy (ran=%d, asked %u times)", ran ? 1 : 0,
               c1.askedPour - c0.askedPour);
        return;
    }
    // The host's reply closes the ask: a grant replays the copy's own playerUsedOn inside it, and its commit follows at once; a
    // refusal closes it with no replay. The carton gone from the hand is the replay's end.
    if (!WaitGT("the host's reply to the pour", kStepSec, [&] { return RQ::dev::PendingId() == 0; })) {
        PS::Mark("end", "I the host answered the pour with no reply");
        return;
    }
    bool cartonAlive = true;
    OnGameThread([&] { cartonAlive = cartonRef.Alive(); });
    if (cartonAlive) {
        Decide(kTagPour, RV::Outcome::Fail, "the pour with a carton in the hand left the carton in it (the host refused it, or the replay did not take it)");
        return;
    }
    // The commit is the host's last word: its level state, applied to this copy, is the event the milk is judged at, and a bound
    // passing without it is INVALID (WaitGT's own verdict).
    if (!WaitGT("the host's level applied to the pour's copy", kStepSec, [&] { return g_levelWrites > 0; })) return;
    Churn copy;
    OnGameThread([&] { copy = ReadChurn(ChurnOf(eid)); });
    if (!copy.ok || copy.milk < kPouredMilk) {
        Decide(kTagPour, RV::Outcome::Fail, "the pour was committed and the host's level left the client's copy at milk %.1f", copy.milk);
        return;
    }
    PS::Mark("done", "the carton went and the milk-100 state landed on the copy");
    UE_LOGI("churn-drill: POUR DONE on client");
}

// ---- nohand ----

void RunNoHandHost() {
    uint32_t eid = 0;
    if (!HostStart(kTagNoHand, eid)) return;
    CH::Counts c0;
    uint32_t answered0 = 0, granted0 = 0, hand0 = 0;
    OnGameThread([&] {
        c0 = CH::Read();
        answered0 = AH::AnsweredTotal(1);
        granted0 = AH::AnsweredFor(1, coop::net::PropActReason::Granted);
        hand0 = AH::TallyOf(AH::Tally::FitFamilyHand);
    });
    PS::Mark("go");
    std::string text;
    if (!Await(kTagNoHand, "forged", kStepSec, text)) return;
    // The forged ask is refused for the carton it lacks; where the host does not look at the hand it is granted, the liar's
    // commit of 1 follows and the host's milk rises: the end of either is the event.
    if (!WaitGT("the host's judgement of the forged pour", kStepSec, [&] { return AH::AnsweredTotal(1) > answered0; })) return;
    bool granted = false;
    OnGameThread([&] { granted = AH::AnsweredFor(1, coop::net::PropActReason::Granted) > granted0; });
    if (granted &&
        !WaitGT("the host's end of the granted pour", kStepSec, [&] {
            const CH::Counts c = CH::Read();
            return c.poured > c0.poured || c.notPoured > c0.notPoured;
        }))
        return;
    CH::Counts c1;
    Churn host;
    uint32_t answered1 = 0, granted1 = 0, hand1 = 0;
    OnGameThread([&] {
        c1 = CH::Read();
        host = ReadChurn(ChurnOf(eid));
        answered1 = AH::AnsweredTotal(1);
        granted1 = AH::AnsweredFor(1, coop::net::PropActReason::Granted);
        hand1 = AH::TallyOf(AH::Tally::FitFamilyHand);
    });
    if (c1.poured > c0.poured || host.milk > 0.f) {
        Decide(kTagNoHand, RV::Outcome::Fail, "a pour with an empty hand filled the host's churn: milk %.1f after %u committed pours (granted %u)",
               host.milk, c1.poured - c0.poured, granted1 - granted0);
        return;
    }
    if (hand1 - hand0 != 1 || answered1 - answered0 != 1 || granted1 != granted0) {
        Decide(kTagNoHand, RV::Outcome::Fail, "the forged pour was refused %u times as '%s' and answered %u times, granted %u (wanted once, answered once, never granted)",
               hand1 - hand0, AH::TallyName(AH::Tally::FitFamilyHand), answered1 - answered0, granted1 - granted0);
        return;
    }
    Decide(kTagNoHand, RV::Outcome::Pass, "a pour with an empty hand was refused (%s) and the host's milk stayed %.1f",
           AH::TallyName(AH::Tally::FitFamilyHand), host.milk);
    UE_LOGI("churn-drill: NOHAND DONE on host");
}

void RunNoHandClient() {
    uint32_t eid = 0;
    if (!ClientStart(kTagNoHand, true, eid)) return;
    std::string text;
    if (!Await(kTagNoHand, "go", kStepSec, text)) return;
    Hand h;
    uint32_t stale0 = 0;
    bool forged = false;
    OnGameThread([&] {
        h = ReadHand();
        stale0 = RQ::dev::LastStaleReply().count;
        forged = ForgeAsk(eid, kOpPour, kForgedId);
    });
    if (!h.ok || h.carton) {
        Decide(kTagNoHand, RV::Outcome::Invalid, "the client's hand is not empty (read=%d, carton=%d)", h.ok ? 1 : 0, h.carton ? 1 : 0);
        return;
    }
    if (!forged) {
        Decide(kTagNoHand, RV::Outcome::Invalid, "the forged pour could not be sent");
        return;
    }
    RQ::dev::LastReply reply;
    if (!WaitGT("the host's answer to the forged pour", kStepSec, [&] {
            reply = RQ::dev::LastStaleReply();
            return reply.count > stale0 && reply.id == kForgedId;
        })) {
        PS::Mark("end", "I the host answered nothing for the forged pour");
        return;
    }
    // The liar: a grant is answered with a commit of 1, whatever the copy's hand did.
    if (reply.granted) {
        bool lied = false;
        OnGameThread([&] { lied = ForgeCommit(eid, kForgedId, 1); });
        if (!lied) {
            Decide(kTagNoHand, RV::Outcome::Invalid, "the liar's commit could not be sent");
            return;
        }
    }
    PS::Mark("forged");
    UE_LOGI("churn-drill: NOHAND DONE on client");
}

// ---- far ----

void RunFarHost() {
    uint32_t eid = 0;
    if (!HostStart(kTagFar, eid)) return;
    ue_wrap::FVector churnAt{};
    CH::Counts c0;
    Churn was;
    bool placed = false;
    uint32_t reach0 = 0, granted0 = 0;
    OnGameThread([&] {
        void* const p = ChurnOf(eid);
        placed = p && E::TryGetActorLocation(p, churnAt);
        c0 = CH::Read();
        was = ReadChurn(p);
        reach0 = AH::AnsweredFor(1, coop::net::PropActReason::Reach);
        granted0 = AH::AnsweredFor(1, coop::net::PropActReason::Granted);
    });
    if (!placed || !was.ok) {
        Decide(kTagFar, RV::Outcome::Invalid, "the host's churn could not be placed or read");
        return;
    }
    PS::Mark("go");
    std::string walked;
    if (!Await(kTagFar, "away", kWalkSec, walked)) return;
    // The judge measures from the client's puppet here: the ask is forged once that body stands past what it allows.
    float puppetCm = 0.f;
    if (!WaitGT("the client's puppet far from the churn", kStepSec, [&] {
            coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
            ue_wrap::FVector at{};
            if (!rp || !rp->valid() || !rp->GetActor() || !E::TryGetActorLocation(rp->GetActor(), at)) return false;
            puppetCm = Dist3(at, churnAt);
            return puppetCm >= kMinAwayCm;
        })) {
        PS::Mark("end", "I the client's puppet did not reach the far place on the host");
        return;
    }
    UE_LOGI("churn-drill: HOST sees the client's puppet %.0f cm from the churn (client measured %s cm)", puppetCm, walked.c_str());
    PS::Mark("far");
    std::string text;
    if (!Await(kTagFar, "answered", kStepSec, text)) return;
    CH::Counts c1;
    Churn host;
    uint32_t reach1 = 0, granted1 = 0;
    OnGameThread([&] {
        c1 = CH::Read();
        host = ReadChurn(ChurnOf(eid));
        reach1 = AH::AnsweredFor(1, coop::net::PropActReason::Reach);
        granted1 = AH::AnsweredFor(1, coop::net::PropActReason::Granted);
    });
    if (!host.ok) {
        Decide(kTagFar, RV::Outcome::Invalid, "the host's churn could not be read");
        return;
    }
    if (host.speed > was.speed || c1.cranked > c0.cranked) {
        Decide(kTagFar, RV::Outcome::Fail, "the forged crank from %.0f cm away ran on the host's churn: speed %.2f -> %.2f, %u cranks run",
               puppetCm, was.speed, host.speed, c1.cranked - c0.cranked);
        return;
    }
    if (reach1 - reach0 != 1 || granted1 != granted0) {
        Decide(kTagFar, RV::Outcome::Fail, "the forged crank was answered %u times as out of reach and granted %u times (wanted once and never)",
               reach1 - reach0, granted1 - granted0);
        return;
    }
    Decide(kTagFar, RV::Outcome::Pass, "the forged crank from %.0f cm away was refused once for reach, and the host's speed stayed %.2f",
           puppetCm, host.speed);
    UE_LOGI("churn-drill: FAR DONE on host");
}

void RunFarClient() {
    uint32_t eid = 0;
    if (!ClientStart(kTagFar, false, eid)) return;
    std::string text;
    if (!Await(kTagFar, "go", kStepSec, text)) return;
    // The walk away, by the director to a navmesh point past what the judge allows from the churn.
    ue_wrap::FVector churn{};
    ue_wrap::FVector goal{};
    bool read = false;
    bool found = false;
    OnGameThread([&] {
        void* const p = ChurnOf(eid);
        void* const me = coop::players::Registry::Get().Local();
        read = p && me && E::TryGetActorLocation(p, churn);
        const float dir[4][2] = {{1.f, 0.f}, {-1.f, 0.f}, {0.f, 1.f}, {0.f, -1.f}};
        for (const auto& d : dir) {
            ue_wrap::FVector at{};
            // A goal counts when the walk's stop short of it (kReachCm and the director's own slack) still ends past kMinAwayCm.
            if (read && !found &&
                E::ProjectToNav(me, {churn.X + d[0] * kAwayCm, churn.Y + d[1] * kAwayCm, churn.Z}, {1000.f, 1000.f, 20000.f}, &at) &&
                Dist3(at, churn) >= kMinAwayCm + kStopSlackCm) {
                goal = at;
                found = true;
            }
        }
    });
    if (!read) {
        Decide(kTagFar, RV::Outcome::Invalid, "the churn's copy could not be placed for the walk away");
        return;
    }
    if (!found) {
        Decide(kTagFar, RV::Outcome::Invalid, "no navmesh point at least %.0f cm from the churn to walk this client to", kMinAwayCm + kStopSlackCm);
        return;
    }
    const bool arrived = meet::WalkToPoint(kTagFar, goal, kReachCm, "away from the churn");
    float awayCm = 0.f;
    OnGameThread([&] {
        ue_wrap::FVector at{};
        void* const me = coop::players::Registry::Get().Local();
        if (me && E::TryGetActorLocation(me, at)) awayCm = Dist3(at, churn);
    });
    if (!arrived) {
        Decide(kTagFar, RV::Outcome::Invalid, "the walk away from the churn did not arrive: it stopped %.0f cm from the churn", awayCm);
        return;
    }
    if (awayCm < kMinAwayCm) {
        Decide(kTagFar, RV::Outcome::Invalid, "the walk ended %.0f cm from the churn, short of the %.0f cm that is past the judge's reach", awayCm,
               kMinAwayCm);
        return;
    }
    char away[32];
    std::snprintf(away, sizeof(away), "%.0f", awayCm);
    UE_LOGI("churn-drill: CLIENT stands %s cm from the churn", away);
    PS::Mark("away", away);
    if (!Await(kTagFar, "far", kStepSec, text)) return;
    uint32_t stale0 = 0;
    bool forged = false;
    OnGameThread([&] {
        stale0 = RQ::dev::LastStaleReply().count;
        forged = ForgeCrank(eid, kForgedId);
    });
    if (!forged) {
        Decide(kTagFar, RV::Outcome::Invalid, "the forged crank could not be sent");
        return;
    }
    // Refused or run, the host answers the request: its reply matches no pending ask, so the stale-reply seam holds it.
    if (!WaitGT("the host's answer to the forged crank", kStepSec, [&] {
            const RQ::dev::LastReply r = RQ::dev::LastStaleReply();
            return r.count > stale0 && r.id == kForgedId;
        })) {
        PS::Mark("end", "I the host answered nothing for the forged crank");
        return;
    }
    PS::Mark("answered");
    UE_LOGI("churn-drill: FAR DONE on client");
}

}  // namespace harness::autotest::churn_drill

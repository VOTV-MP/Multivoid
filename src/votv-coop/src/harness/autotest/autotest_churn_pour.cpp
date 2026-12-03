// harness/autotest/autotest_churn_pour.cpp -- TEST-ONLY: the butter churn drill's pour, nohand and far arms (the churn,
// take, return and race arms: autotest_churn.cpp). A verdict is decided by an event; a bound passing with none is INVALID.
//   pour    The client's hand takes a carton of milk (the hand's own pick: drill_hand) and it presses the churn's pour
//         where it stands: asked, granted, the copy's own playerUsedOn runs and the carton is gone, the answer is op 6 and
//         the host's milk-100 state lands. FAIL at the answer "not poured" or at a state that never changes the milk.
//         `rig: VERDICT churn-pour`.
//   nohand  With an empty hand the client forges a pour, a liar that answers a grant "poured": the ask is refused for the
//         carton. Red churn_pour_nohand (the host checks neither the hand nor the spend): the pour is granted, the lie
//         pours, and the drill FAILS when the host's milk rises. `rig: VERDICT churn-nohand`.
//   far     The client walks to a navmesh point past the judge's reach of the churn and forges a crank there: refused,
//         answered with the host's state, with a cue, and the host's speed stays. Red churn_reach_off: the crank runs and
//         the drill FAILS at the host's speed rising. `rig: VERDICT churn-far`.

#include "harness/autotest.h"
#include "disc_drills.h"      // co-located private headers (src tree, not include/)
#include "gt_wait.h"
#include "autotest_churn_detail.h"
#include "harness/autotest/meet.h"
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/dev/drill_hand.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/butter_churn_sync.h"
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
namespace BC = coop::butter_churn_sync;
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

}  // namespace

// ---- pour ----

void RunPourHost() {
    uint32_t eid = 0;
    if (!HostStart(kTagPour, eid)) return;
    BC::Counts c0;
    OnGameThread([&] { c0 = BC::Read(); });
    PS::Mark("go");
    std::string text;
    if (!Await(kTagPour, "done", kStepSec, text)) return;
    BC::Counts c1;
    Churn host;
    OnGameThread([&] {
        c1 = BC::Read();
        host = ReadChurn(ChurnOf(eid));
    });
    if (c1.poured - c0.poured != 1 || host.milk < kPouredMilk) {
        Decide(kTagPour, RV::Outcome::Fail, "the host's churn reads milk %.1f after %u confirmed pours (wanted 100 and 1; not poured %u, refused %u)",
               host.milk, c1.poured - c0.poured, c1.notPoured - c0.notPoured, c1.refused - c0.refused);
        return;
    }
    Decide(kTagPour, RV::Outcome::Pass, "the pour was granted once, ran on the client's copy and was confirmed; the host's churn holds milk %.0f: %s",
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
    BC::Counts c0;
    bool ran = false;
    OnGameThread([&] {
        c0 = BC::Read();
        void* const copy = ChurnOf(eid);
        ran = copy && PressUsedOn(copy);
    });
    BC::Counts c1;
    OnGameThread([&] { c1 = BC::Read(); });
    if (!ran || c1.askedByOp[2] - c0.askedByOp[2] != 1) {
        Decide(kTagPour, RV::Outcome::Invalid, "the pour could not be pressed on the copy (ran=%d, asked %u times)", ran ? 1 : 0,
               c1.askedByOp[2] - c0.askedByOp[2]);
        return;
    }
    // The host answers the ask with a grant (the copy's own body runs and answers) or with a refusal's state alone: either
    // landing is the event, and a bound passing is INVALID.
    bool answered = false;
    if (!WaitGT("the host's grant or refusal of the pour", kStepSec, [&] {
            const BC::Counts c = BC::Read();
            answered = c.askedByOp[6] + c.askedByOp[7] > c0.askedByOp[6] + c0.askedByOp[7];
            return answered || c.received > c0.received;
        })) {
        PS::Mark("end", "I the host answered the pour with neither a grant nor a refusal");
        return;
    }
    OnGameThread([&] { c1 = BC::Read(); });
    if (!answered) {
        Decide(kTagPour, RV::Outcome::Fail, "the host refused the pour with a carton in the hand (a state with no grant)");
        return;
    }
    if (c1.askedByOp[7] > c0.askedByOp[7]) {
        Decide(kTagPour, RV::Outcome::Fail, "the granted pour ran on the copy and the carton did not go (answered not poured)");
        return;
    }
    // The grant was one state and the host's confirmation of the answer is the next: its landing is the event the milk is
    // judged at.
    if (!WaitGT("the host's confirmation of the pour", kStepSec, [&] { return BC::Read().received >= c0.received + 2; })) {
        PS::Mark("end", "I the pour was answered as poured and the host confirmed nothing");
        return;
    }
    Churn copy;
    bool cartonAlive = true;
    OnGameThread([&] {
        copy = ReadChurn(ChurnOf(eid));
        cartonAlive = cartonRef.Alive();
    });
    if (!copy.ok || copy.milk < kPouredMilk) {
        Decide(kTagPour, RV::Outcome::Fail, "the pour was answered as poured and the host's confirmation left the client's copy at milk %.1f", copy.milk);
        return;
    }
    if (cartonAlive) {
        Decide(kTagPour, RV::Outcome::Fail, "the pour was answered as poured and the carton in the client's hand is still alive");
        return;
    }
    PS::Mark("done", "the carton went and the milk-100 state landed on the copy");
    UE_LOGI("churn-drill: POUR DONE on client");
}

// ---- nohand ----

void RunNoHandHost() {
    uint32_t eid = 0;
    if (!HostStart(kTagNoHand, eid)) return;
    BC::Counts c0;
    OnGameThread([&] { c0 = BC::Read(); });
    PS::Mark("go");
    std::string text;
    if (!Await(kTagNoHand, "forged", kStepSec, text)) return;
    // The forged ask is refused for the carton it lacks; where the host does not look at the hand it is granted, the liar's
    // copy answers "poured" and the host's milk rises: the end of either is the event.
    const BC::Why no0 = BC::Why::NoCarton;
    if (!WaitGT("the host's judgement of the forged pour", kStepSec, [&] {
            const BC::Counts c = BC::Read();
            return c.refusedBy[static_cast<int>(no0)] > c0.refusedBy[static_cast<int>(no0)] || c.grantedPour > c0.grantedPour;
        }))
        return;
    bool granted = false;
    OnGameThread([&] { granted = BC::Read().grantedPour > c0.grantedPour; });
    if (granted &&
        !WaitGT("the host's end of the granted pour", kStepSec, [&] {
            const BC::Counts c = BC::Read();
            return c.poured > c0.poured || c.notPoured > c0.notPoured;
        }))
        return;
    BC::Counts c1;
    Churn host;
    OnGameThread([&] {
        c1 = BC::Read();
        host = ReadChurn(ChurnOf(eid));
    });
    if (c1.poured > c0.poured || host.milk > 0.f) {
        Decide(kTagNoHand, RV::Outcome::Fail, "a pour with an empty hand filled the host's churn: milk %.1f after %u confirmed pours (granted %u)",
               host.milk, c1.poured - c0.poured, c1.grantedPour - c0.grantedPour);
        return;
    }
    const BC::Why no = BC::Why::NoCarton;
    if (c1.refusedBy[static_cast<int>(no)] - c0.refusedBy[static_cast<int>(no)] != 1 || c1.answered <= c0.answered) {
        Decide(kTagNoHand, RV::Outcome::Fail, "the forged pour was refused %u times as '%s' and answered %u times (wanted once and answered)",
               c1.refusedBy[static_cast<int>(no)] - c0.refusedBy[static_cast<int>(no)], BC::WhyName(no), c1.answered - c0.answered);
        return;
    }
    Decide(kTagNoHand, RV::Outcome::Pass, "a pour with an empty hand was refused (%s) and the host's milk stayed %.1f",
           BC::WhyName(no), host.milk);
    UE_LOGI("churn-drill: NOHAND DONE on host");
}

void RunNoHandClient() {
    uint32_t eid = 0;
    if (!ClientStart(kTagNoHand, true, eid)) return;
    std::string text;
    if (!Await(kTagNoHand, "go", kStepSec, text)) return;
    Hand h;
    BC::Counts c0;
    bool forged = false;
    OnGameThread([&] {
        h = ReadHand();
        c0 = BC::Read();
        void* const copy = ChurnOf(eid);
        BC::dev::LiePoured(true);
        forged = copy && BC::dev::ForgeAsk(copy, 2);
    });
    if (!h.ok || h.carton) {
        Decide(kTagNoHand, RV::Outcome::Invalid, "the client's hand is not empty (read=%d, carton=%d)", h.ok ? 1 : 0, h.carton ? 1 : 0);
        return;
    }
    if (!forged) {
        Decide(kTagNoHand, RV::Outcome::Invalid, "the forged pour could not be sent");
        return;
    }
    PS::Mark("forged");
    UE_LOGI("churn-drill: NOHAND DONE on client");
}

// ---- far ----

void RunFarHost() {
    uint32_t eid = 0;
    if (!HostStart(kTagFar, eid)) return;
    ue_wrap::FVector churnAt{};
    BC::Counts c0;
    Churn was;
    bool placed = false;
    OnGameThread([&] {
        void* const p = ChurnOf(eid);
        placed = p && E::TryGetActorLocation(p, churnAt);
        c0 = BC::Read();
        was = ReadChurn(p);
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
    BC::Counts c1;
    Churn host;
    OnGameThread([&] {
        c1 = BC::Read();
        host = ReadChurn(ChurnOf(eid));
    });
    if (!host.ok) {
        Decide(kTagFar, RV::Outcome::Invalid, "the host's churn could not be read");
        return;
    }
    if (host.speed > was.speed || c1.churned > c0.churned) {
        Decide(kTagFar, RV::Outcome::Fail, "the forged crank from %.0f cm away ran on the host's churn: speed %.2f -> %.2f, %u cranks run",
               puppetCm, was.speed, host.speed, c1.churned - c0.churned);
        return;
    }
    const BC::Why reachWhy = BC::Why::OutOfReach;
    if (c1.refusedBy[static_cast<int>(reachWhy)] - c0.refusedBy[static_cast<int>(reachWhy)] != 1 || c1.answered - c0.answered != 1 ||
        c1.cues - c0.cues != 1) {
        Decide(kTagFar, RV::Outcome::Fail, "the forged crank was refused %u times as '%s', answered %u times, cued %u times (wanted once each)",
               c1.refusedBy[static_cast<int>(reachWhy)] - c0.refusedBy[static_cast<int>(reachWhy)], BC::WhyName(reachWhy), c1.answered - c0.answered,
               c1.cues - c0.cues);
        return;
    }
    Decide(kTagFar, RV::Outcome::Pass, "the forged crank from %.0f cm away was refused once (%s), answered and cued, and the host's speed stayed %.2f",
           puppetCm, BC::WhyName(reachWhy), host.speed);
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
    uint32_t received0 = 0;
    bool forged = false;
    OnGameThread([&] {
        received0 = BC::Read().received;
        forged = BC::dev::ForgeAsk(ChurnOf(eid), 1);
    });
    if (!forged) {
        Decide(kTagFar, RV::Outcome::Invalid, "the forged crank could not be sent");
        return;
    }
    // Refused, the host puts its own state on the copy; run, it announces the crank's: either lands as a state.
    if (!WaitGT("the host's answer to the forged crank", kStepSec, [&] { return BC::Read().received > received0; })) {
        PS::Mark("end", "I the host answered nothing for the forged crank");
        return;
    }
    PS::Mark("answered");
    UE_LOGI("churn-drill: FAR DONE on client");
}

}  // namespace harness::autotest::churn_drill

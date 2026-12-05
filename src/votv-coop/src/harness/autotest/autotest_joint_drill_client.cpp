// harness/autotest/autotest_joint_drill_client.cpp -- TEST-ONLY: the joint drill's clients (see autotest_joint_drill.cpp).
// Client 1 runs each verb as its player's own on its copies (the weld's own call, the strut maker's clicks with its view
// aimed by the director, a bottle copy set in a block), checks the lane refused it there where it must, sends its marker
// behind the ask, and reads its copies at the host's marker behind the host's words. Client 2 is the join arm's joiner.

#include "harness/autotest.h"
#include "disc_drills.h"      // co-located private headers (src tree, not include/)
#include "gt_wait.h"
#include "autotest_joint_drill_detail.h"
#include "harness/autotest/meet.h"
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/dev/director/aim_fan.h"
#include "coop/dev/drill_hand.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/joint_sync.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string>

namespace harness::autotest::joint_drill {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace N  = coop::net;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace JS = coop::joint_sync;
using disc_drill::OnGameThread;

namespace {

void Got(int a, int b) {
    char t[32];
    std::snprintf(t, sizeof(t), "%d %d", a, b);
    PS::Mark("got", t);
}

// The client's part in the arm is over: it waits for the host's verdict, which ends every peer's run.
void AwaitEnd() {
    std::string end;
    PS::WaitFor("the host's verdict", kStepSec, [&] { return PS::Peek("end", end); }, false);
}

// The copy of `eid` bound here (a held word for it taken at its bind); false on a bound passing, said INVALID.
bool AwaitCopy(const char* tag, uint32_t eid, const char* what) {
    if (WaitGT("the copy bound", 60, [&] { return PropOf(eid) != nullptr; }, false)) return true;
    Decide(tag, RV::Outcome::Invalid, "the copy of %s (eid %u) never came", what, eid);
    return false;
}

// An item put in the player's hand by its class's own row name, once a walk is over (the director's walk empties it).
bool TakeIntoHand(const wchar_t* cls) {
    bool taken = false;
    OnGameThread([&] {
        void* const cdo = R::FindClassDefaultObject(cls);
        const int32_t on = cdo ? R::FindPropertyOffset(R::ClassOf(cdo), L"name") : -1;
        if (on < 0) return;
        const std::wstring row = R::ToString(*reinterpret_cast<R::FName*>(static_cast<char*>(cdo) + on));
        taken = coop::dev::drill_hand::TakeIntoHandNow(row.c_str(), cls);
    });
    return taken;
}

// The view turned until the player's own trace names `eid`'s copy.
bool AimAt(const char* tag, uint32_t eid, const char* what) {
    coop::director::AimFan fan;
    auto st = coop::director::AimFan::State::Working;
    WaitGT("the client's view on the block", 60, [&] {
        void* const me = coop::players::Registry::Get().Local();
        void* const p = PropOf(eid);
        ue_wrap::FVector o{}, e{};
        if (!me || !p || !E::GetActorBounds(p, true, o, e)) return false;
        st = fan.Tick(me, o, E::ReadMainPlayerHitActor(me) == p);
        return st != coop::director::AimFan::State::Working;
    }, false);
    if (st == coop::director::AimFan::State::Aimed) return true;
    Decide(tag, RV::Outcome::Invalid, "the client's view never named %s (%d poses)", what, fan.Poses());
    return false;
}

bool WalkTo(const char* tag, uint32_t eid, const char* what) {
    ue_wrap::FVector at{};
    bool read = false;
    OnGameThread([&] {
        void* const p = PropOf(eid);
        read = p && E::TryGetActorLocation(p, at);
    });
    if (read && meet::WalkToPoint(tag, at, kReachCm, what)) return true;
    Decide(tag, RV::Outcome::Invalid, "the walk to %s did not arrive", what);
    return false;
}

void Weld(const char* tag) {
    Fixture f;
    if (!ClientStart(tag, f)) return;
    std::string text;
    if (!Await(tag, "go", kStepSec, text)) return;
    bool stood = false;
    OnGameThread([&] { stood = WeldBy(PropOf(f.a), PropOf(f.b)) != nullptr; });
    if (stood) {
        Decide(tag, RV::Outcome::Fail, "the client's weld stood on its copy: it is taken down and asked");
        return;
    }
    const uint32_t since = MarksNow();
    SendMark(kWelded);
    if (!AwaitMark(tag, kWeldDone, since, kStepSec)) return;
    int welded = 0;
    OnGameThread([&] { welded = WeldBetween(PropOf(f.a), PropOf(f.b)) ? 1 : 0; });
    Got(welded, 0);
    AwaitEnd();
}

// The strut maker's own verb by the local player, as its mouse button runs it.
bool MakerVerb(const wchar_t* fn) {
    void* const maker = coop::hand_item::LocalHandActor();
    ue_wrap::ParamFrame f(maker ? R::FindDispatchFunctionCached(R::ClassOf(maker), fn) : nullptr);
    if (!f.valid()) return false;
    f.Set<void*>(L"player", coop::players::Registry::Get().Local());
    return ue_wrap::Call(maker, f);
}

void Strut(const char* tag) {
    Fixture f;
    if (!ClientStart(tag, f) || !WalkTo(tag, f.a, "block A")) return;
    if (!TakeIntoHand(kMaker)) {
        Decide(tag, RV::Outcome::Invalid, "the strut maker could not be put in the client's hand");
        return;
    }
    // Its press on block A, then the view on block B until the maker's own tick follows the aim there.
    if (!AimAt(tag, f.a, "block A")) return;
    OnGameThread([&] { MakerVerb(L"playerHandUse_RMB"); });
    if (!AimAt(tag, f.b, "block B")) return;
    if (!WaitGT("the maker's end B on block B", 30, [&] {
            void* const maker = coop::hand_item::LocalHandActor();
            void* const b = PropOf(f.b);
            const int32_t off = maker ? R::FindPropertyOffset(R::ClassOf(maker), L"loc") : -1;
            ue_wrap::FVector at{};
            return off >= 0 && b && E::TryGetActorLocation(b, at) &&
                   Dist3(*reinterpret_cast<ue_wrap::FVector*>(static_cast<char*>(maker) + off), at) < 100.f;
        }, false)) {
        Decide(tag, RV::Outcome::Invalid, "the strut maker's end never followed the aim to block B");
        return;
    }
    PS::Mark("armed");
    std::string text;
    if (!Await(tag, "go", kStepSec, text)) return;
    int before = 0, after = 0;
    OnGameThread([&] {
        before = static_cast<int>(R::FindObjectsByClass(L"prop_gst_C").size());
        MakerVerb(L"playerHandRelease_RMB");
        after = static_cast<int>(R::FindObjectsByClass(L"prop_gst_C").size());
    });
    if (after != before) {
        Decide(tag, RV::Outcome::Fail, "the client's release spawned a strut on its copy: it is refused there and asked");
        return;
    }
    const uint32_t since = MarksNow();
    SendMark(kStrutted);
    if (!AwaitMark(tag, kStrutDone, since, kStepSec) || !Await(tag, "strut", kStepSec, text)) return;
    const uint32_t eid = static_cast<uint32_t>(std::strtoul(text.c_str(), nullptr, 10));
    if (!AwaitCopy(tag, eid, "the host's strut")) return;
    int tied = 0;
    OnGameThread([&] { tied = StrutTied(PropOf(eid), PropOf(f.a), PropOf(f.b)) ? 1 : 0; });
    Got(tied, 0);
    AwaitEnd();
}

void Glue(const char* tag) {
    Fixture f;
    if (!ClientStart(tag, f)) return;
    std::string text;
    if (!Await(tag, "go", kStepSec, text)) return;
    // The copy set as the host set its bottle: its ticks there are refused, or it glues (the red).
    const uint32_t r0 = JS::Read().tickRefused;
    bool placed = false;
    OnGameThread([&] { placed = PlaceBottle(PropOf(f.bottle), PropOf(f.a)); });
    if (!placed) {
        Decide(tag, RV::Outcome::Invalid, "the client's bottle copy could not be set in the block");
        return;
    }
    int glued = 0;
    if (!WaitGT("the bottle copy's ticks in the block", 30, [&] {
            const int32_t off = R::FindPropertyOffset(R::ClassOf(PropOf(f.bottle)), L"glued");
            glued = off >= 0 && *(static_cast<uint8_t*>(PropOf(f.bottle)) + off) ? 1 : 0;
            return glued || JS::Read().tickRefused >= r0 + kTicksSeen;
        }, false)) {
        Decide(tag, RV::Outcome::Invalid, "the client's bottle copy neither ticked nor glued");
        return;
    }
    const uint32_t since = MarksNow();
    PS::Mark("ticked");
    if (!AwaitMark(tag, kGlueDone, since, kStepSec)) return;
    int points = 0;
    OnGameThread([&] { points = PointsOn(PropOf(f.a)); });
    Got(points, glued);
    AwaitEnd();
}

void Bottle(const char* tag) {
    Fixture f;
    if (!ClientStart(tag, f) || !WalkTo(tag, f.a, "block A")) return;
    if (!TakeIntoHand(kBottle)) {
        Decide(tag, RV::Outcome::Invalid, "the glue bottle could not be put in the client's hand");
        return;
    }
    PS::Mark("armed");
    std::string text;
    if (!Await(tag, "go", kStepSec, text)) return;
    bool placed = false;
    OnGameThread([&] { placed = BlockOnNozzle(PropOf(f.a), coop::hand_item::LocalHandActor()); });
    if (!placed) {
        Decide(tag, RV::Outcome::Invalid, "the client's copy of the block could not be set on its bottle's nozzle");
        return;
    }
    // The bottle's own tick glues on its edge, and the lane takes the point away in that tick's end.
    int own = -1;
    if (!WaitGT("the client's bottle glued", 30, [&] {
            void* const bottle = coop::hand_item::LocalHandActor();
            const int32_t off = bottle ? R::FindPropertyOffset(R::ClassOf(bottle), L"glued") : -1;
            if (off < 0 || !*(static_cast<uint8_t*>(bottle) + off)) return false;
            own = PointsOn(PropOf(f.a));
            return true;
        }, false)) {
        Decide(tag, RV::Outcome::Invalid, "the client's bottle never glued the block on its nozzle");
        return;
    }
    if (own != 0) {
        Decide(tag, RV::Outcome::Fail, "the client's own glue point stood on its copy: it is taken away and asked");
        return;
    }
    const uint32_t since = MarksNow();
    SendMark(kBottled);
    if (!AwaitMark(tag, kBottleDone, since, kStepSec)) return;
    int points = 0;
    OnGameThread([&] { points = PointsOn(PropOf(f.a)); });
    Got(points, 0);
    AwaitEnd();
}

// The forged arm's walk away from block B: the director to a navmesh point past what the judge allows.
bool WalkAway(const char* tag, uint32_t eid) {
    ue_wrap::FVector b{}, goal{};
    bool read = false, found = false;
    OnGameThread([&] {
        void* const p = PropOf(eid);
        void* const me = coop::players::Registry::Get().Local();
        read = p && me && E::TryGetActorLocation(p, b);
        const float dir[4][2] = {{1.f, 0.f}, {-1.f, 0.f}, {0.f, 1.f}, {0.f, -1.f}};
        for (const auto& d : dir) {
            ue_wrap::FVector at{};
            if (read && !found &&
                E::ProjectToNav(me, {b.X + d[0] * kAwayCm, b.Y + d[1] * kAwayCm, b.Z}, {1000.f, 1000.f, 20000.f}, &at) &&
                Dist3(at, b) >= kMinAwayCm + kStopSlackCm) {
                goal = at;
                found = true;
            }
        }
    });
    if (!read || !found) {
        Decide(tag, RV::Outcome::Invalid, "no navmesh point at least %.0f cm from block B to walk to", kMinAwayCm + kStopSlackCm);
        return false;
    }
    if (!meet::WalkToPoint(tag, goal, kReachCm, "away from block B")) {
        Decide(tag, RV::Outcome::Invalid, "the walk away from block B did not arrive");
        return false;
    }
    float away = 0.f;
    OnGameThread([&] {
        ue_wrap::FVector at{};
        void* const me = coop::players::Registry::Get().Local();
        if (me && E::TryGetActorLocation(me, at)) away = Dist3(at, b);
    });
    if (away < kMinAwayCm) {
        Decide(tag, RV::Outcome::Invalid, "the walk ended %.0f cm from block B, short of %.0f", away, kMinAwayCm);
        return false;
    }
    char t[32];
    std::snprintf(t, sizeof(t), "%.0f", away);
    PS::Mark("away", t);
    return true;
}

void Forged(const char* tag) {
    Fixture f;
    if (!ClientStart(tag, f) || !WalkAway(tag, f.b)) return;
    std::string text;
    if (!Await(tag, "go", kStepSec, text)) return;
    OnGameThread([&] {
        N::Session& s = harness::session_runtime::Session();
        N::WeldAskPayload w{};
        w.eidB = f.b;                     // a weld of no prop A
        s.SendReliable(N::ReliableKind::WeldAsk, &w, sizeof(w));
        w = N::WeldAskPayload{};
        w.eidA = f.a;
        w.eidB = f.b;
        w.relA[0] = std::numeric_limits<float>::quiet_NaN();   // a place that is no number
        s.SendReliable(N::ReliableKind::WeldAsk, &w, sizeof(w));
        w.relA[0] = 0.f;
        w.eidB = 0x7FFFFFF0u;             // a prop B not here
        s.SendReliable(N::ReliableKind::WeldAsk, &w, sizeof(w));
        w.eidB = f.b;                     // a weld of the blocks, from far away
        s.SendReliable(N::ReliableKind::WeldAsk, &w, sizeof(w));
        N::GstAskPayload g{};
        g.eidA = f.a;
        g.eidB = f.b;
        g.fixA = 5;                       // a fix past one
        g.scale[0] = g.scale[1] = g.scale[2] = 1.f;
        s.SendReliable(N::ReliableKind::GstAsk, &g, sizeof(g));
        g.fixA = 1;                       // a strut, the hand holding no maker
        g.fixB = 1;
        void* const b = PropOf(f.b);
        ue_wrap::FVector at{};
        if (b && E::TryGetActorLocation(b, at)) {
            g.loc[0] = g.locB[0] = at.X;
            g.loc[1] = g.locB[1] = at.Y;
            g.loc[2] = g.locB[2] = at.Z;
        }
        s.SendReliable(N::ReliableKind::GstAsk, &g, sizeof(g));
        N::GlueBornPayload p{};
        p.eid = f.a;
        p.rel[1] = std::numeric_limits<float>::infinity();   // a place past every bound
        s.SendReliable(N::ReliableKind::GlueAsk, &p, sizeof(p));
        p.rel[1] = 0.f;                   // a glue point, the hand holding no bottle
        s.SendReliable(N::ReliableKind::GlueAsk, &p, sizeof(p));
    });
    SendMark(kForged);
    AwaitEnd();
}

}  // namespace

void RunClient(Arm arm) {
    const char* const tag = TagOf(arm);
    switch (arm) {
    case Arm::Weld:   Weld(tag); break;
    case Arm::Strut:  Strut(tag); break;
    case Arm::Glue:   Glue(tag); break;
    case Arm::Bottle: Bottle(tag); break;
    case Arm::Forged: Forged(tag); break;
    case Arm::Join: {   // client 1 stands by while client 2 joins
        Fixture f;
        if (ClientStart(tag, f)) PS::WaitFor("the host's verdict", kJoinSec, [] { std::string e; return PS::Peek("end", e); }, false);
        break;
    }
    case Arm::Off: break;
    }
    UE_LOGI("joint-drill: CLIENT %s done", tag);
}

void RunJoiner() {
    const char* const tag = TagOf(Arm::Join);
    std::string text;
    if (!Await(tag, "placed2", kJoinSec, text)) return;
    Fixture f;
    uint32_t gst = 0;
    if (!ParseFixture(text, f) || sscanf_s(text.c_str(), "%*u %*u %*u %*u %*u %u", &gst) != 1) {
        Decide(tag, RV::Outcome::Invalid, "the host's placed2 text '%s' does not parse", text.c_str());
        return;
    }
    if (!AwaitMark(tag, kJoined, 0, kStepSec)) return;
    for (const uint32_t e : {f.a, f.b, f.c, f.d, gst})
        if (!AwaitCopy(tag, e, "a joint's prop")) return;
    int welded = 0, tied = 0, points = 0;
    OnGameThread([&] {
        welded = WeldBetween(PropOf(f.a), PropOf(f.b)) ? 1 : 0;
        tied = StrutTied(PropOf(gst), PropOf(f.c), PropOf(f.d)) ? 1 : 0;
        points = PointsOn(PropOf(f.c));
    });
    char t[32];
    std::snprintf(t, sizeof(t), "%d %d %d", welded, tied, points);
    PS::Mark("got2", t);
    UE_LOGI("joint-drill: JOINER read welded=%d tied=%d points=%d", welded, tied, points);
}

}  // namespace harness::autotest::joint_drill

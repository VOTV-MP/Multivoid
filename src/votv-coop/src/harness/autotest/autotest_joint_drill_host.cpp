// harness/autotest/autotest_joint_drill_host.cpp -- TEST-ONLY: the joint drill's host (see autotest_joint_drill.cpp). It
// drops the fixture, judges each client verb once the client's marker behind its ask has landed and the lane's queues are
// empty, and sends its own marker behind its words for the client's read. It says every PASS.

#include "harness/autotest.h"
#include "disc_drills.h"      // co-located private headers (src tree, not include/)
#include "gt_wait.h"
#include "autotest_joint_drill_detail.h"
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/element/registry.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/joint_sync.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <cstdint>
#include <cstdio>
#include <string>

namespace harness::autotest::joint_drill {

namespace R  = ue_wrap::reflection;
namespace EL = coop::element;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace JS = coop::joint_sync;
using disc_drill::OnGameThread;

namespace {

JS::Counts Counts() {
    JS::Counts c;
    OnGameThread([&] { c = JS::Read(); });
    return c;
}

// The client's report `name`: its words, read as numbers.
bool Report(const char* tag, const char* name, int& a, int& b) {
    std::string said;
    if (!Await(tag, name, kStepSec, said)) return false;
    a = b = -1;
    if (sscanf_s(said.c_str(), "%d %d", &a, &b) < 1) {
        Decide(tag, RV::Outcome::Invalid, "the client's '%s' report '%s' does not parse", name, said.c_str());
        return false;
    }
    return true;
}

// The host's strut from `a` to `b` (its actor_a and actor_b), null for none.
void* StrutOf(void* a, void* b) {
    for (void* g : R::FindObjectsByClass(L"prop_gst_C")) {
        if (!g || !R::IsLive(g) || R::NameStartsWith(R::NameOf(g), L"Default__")) continue;
        const int32_t oa = R::FindPropertyOffset(R::ClassOf(g), L"actor_a");
        const int32_t ob = R::FindPropertyOffset(R::ClassOf(g), L"actor_b");
        if (oa >= 0 && ob >= 0 && *reinterpret_cast<void**>(static_cast<char*>(g) + oa) == a &&
            *reinterpret_cast<void**>(static_cast<char*>(g) + ob) == b)
            return g;
    }
    return nullptr;
}

// The strut's element id once the prop lane has given it one; 0 on a bound passing (said INVALID).
uint32_t StrutEid(const char* tag, void* gst) {
    uint32_t eid = 0;
    if (WaitGT("the strut's element id", 30, [&] {
            const EL::ElementId e = gst && R::IsLive(gst) ? EL::Registry::Get().EidForActor(gst) : EL::kInvalidId;
            eid = e == EL::kInvalidId ? 0 : static_cast<uint32_t>(e);
            return eid != 0;
        }, false))
        return eid;
    Decide(tag, RV::Outcome::Invalid, "the host's strut was never given an element id");
    return 0;
}

// The host's bottle set in block `on`, and its one point there.
bool HostGlue(const char* tag, uint32_t bottle, uint32_t on) {
    const uint32_t g0 = Counts().glues;
    bool placed = false;
    OnGameThread([&] { placed = PlaceBottle(PropOf(bottle), PropOf(on)); });
    if (!placed) {
        Decide(tag, RV::Outcome::Invalid, "the host's glue bottle could not be set in the block");
        return false;
    }
    if (!WaitGT("the host's bottle's point sent", 30, [&] { return JS::Read().glues > g0; }, false)) {
        Decide(tag, RV::Outcome::Invalid, "the host's glue bottle left no point on the block");
        return false;
    }
    return true;
}

void Weld(const char* tag) {
    Fixture f;
    if (!HostStart(tag, f, 2, false)) return;
    const uint32_t marks = MarksNow();
    const JS::Counts c0 = Counts();
    PS::Mark("go");
    if (!AwaitMark(tag, kWelded, marks, kStepSec) || !AwaitDrained(tag)) return;
    const JS::Counts c1 = Counts();
    void* weld = nullptr;
    OnGameThread([&] { weld = WeldBetween(PropOf(f.a), PropOf(f.b)); });
    if (c1.welds == c0.welds || !weld) {
        Decide(tag, RV::Outcome::Fail, "the client's weld did not reach the host: no weld of block A to B (refused %u)",
               c1.refused - c0.refused);
        return;
    }
    SendMark(kWeldDone);
    int welded = 0, unused = 0;
    if (!Report(tag, "got", welded, unused)) return;
    if (welded != 1) Decide(tag, RV::Outcome::Fail, "the client holds no copy of the host's weld of block A to B");
    else Decide(tag, RV::Outcome::Pass, "the client's weld was taken down and asked, the host welded, and the client holds the host's weld");
}

void Strut(const char* tag) {
    Fixture f;
    if (!HostStart(tag, f, 2, false)) return;
    std::string text;
    if (!Await(tag, "armed", kWalkSec, text)) return;
    if (!WaitGT("the client's strut maker in its hand on the host", 30, [] { return coop::hand_item::HeldClassIsA(1, kMaker); }, false)) {
        Decide(tag, RV::Outcome::Invalid, "the host never saw the client's strut maker in its hand");
        return;
    }
    const uint32_t marks = MarksNow();
    const JS::Counts c0 = Counts();
    PS::Mark("go");
    if (!AwaitMark(tag, kStrutted, marks, kStepSec) || !AwaitDrained(tag)) return;
    void* gst = nullptr;
    OnGameThread([&] { gst = StrutOf(PropOf(f.a), PropOf(f.b)); });
    if (!gst) {
        Decide(tag, RV::Outcome::Fail, "the client's strut did not reach the host: no strut from block A to B (refused %u)",
               Counts().refused - c0.refused);
        return;
    }
    const uint32_t eid = StrutEid(tag, gst);
    if (!eid) return;
    if (!WaitGT("the host's tie of the strut", 30, [&] { return JS::Read().struts > c0.struts; }, false)) {
        Decide(tag, RV::Outcome::Invalid, "the host's strut was never filed as tied");
        return;
    }
    PS::Mark("strut", std::to_string(eid));
    SendMark(kStrutDone);
    int tied = 0, unused = 0;
    if (!Report(tag, "got", tied, unused)) return;
    if (tied != 1) Decide(tag, RV::Outcome::Fail, "the client's copy of the host's strut eid %u is not tied to blocks A and B", eid);
    else Decide(tag, RV::Outcome::Pass, "the client's strut was refused on its copy and asked, the host made it, and the client's copy is tied as the host's");
}

void Glue(const char* tag) {
    Fixture f;
    if (!HostStart(tag, f, 1, true)) return;
    if (!HostGlue(tag, f.bottle, f.a)) return;
    PS::Mark("go");
    std::string text;
    if (!Await(tag, "ticked", kStepSec, text)) return;
    SendMark(kGlueDone);
    int points = -1, glued = -1;
    if (!Report(tag, "got", points, glued)) return;
    int host = 0;
    OnGameThread([&] { host = PointsOn(PropOf(f.a)); });
    if (points == 0) Decide(tag, RV::Outcome::Fail, "the client holds no glue point on the block, the host %d", host);
    else if (points != host || glued == 1)
        Decide(tag, RV::Outcome::Fail, "the client holds %d glue points on the block, the host %d: its own bottle copy glued", points, host);
    else Decide(tag, RV::Outcome::Pass, "the host's bottle glued the block, the client holds that point, and its own bottle copy glued nothing");
}

void Bottle(const char* tag) {
    Fixture f;
    if (!HostStart(tag, f, 1, false)) return;
    std::string text;
    if (!Await(tag, "armed", kWalkSec, text)) return;
    if (!WaitGT("the client's glue bottle in its hand on the host", 30, [] { return coop::hand_item::HeldClassIsA(1, kBottle); }, false)) {
        Decide(tag, RV::Outcome::Invalid, "the host never saw the client's glue bottle in its hand");
        return;
    }
    const uint32_t marks = MarksNow();
    const JS::Counts c0 = Counts();
    PS::Mark("go");
    if (!AwaitMark(tag, kBottled, marks, kStepSec) || !AwaitDrained(tag)) return;
    const JS::Counts c1 = Counts();
    int host = 0;
    OnGameThread([&] { host = PointsOn(PropOf(f.a)); });
    if (c1.glues == c0.glues || host != 1) {
        Decide(tag, RV::Outcome::Fail, "the client's glue did not reach the host: %d points on its block (refused %u)", host,
               c1.refused - c0.refused);
        return;
    }
    SendMark(kBottleDone);
    int points = -1, unused = 0;
    if (!Report(tag, "got", points, unused)) return;
    if (points != 1) Decide(tag, RV::Outcome::Fail, "the client holds %d glue points on the block, the host 1", points);
    else Decide(tag, RV::Outcome::Pass, "the client's own glue was taken away and asked, the host made it, and each holds that one point");
}

void Join(const char* tag) {
    Fixture f;
    if (!HostStart(tag, f, 4, true)) return;
    void* weld = nullptr;
    void* gst = nullptr;
    OnGameThread([&] {
        weld = WeldBy(PropOf(f.a), PropOf(f.b));
        gst = StrutBy(PropOf(f.c), PropOf(f.d));
    });
    if (!weld || !gst) {
        Decide(tag, RV::Outcome::Invalid, "the host's weld or strut did not stand (weld %d, strut %d)", weld ? 1 : 0, gst ? 1 : 0);
        return;
    }
    const uint32_t eid = StrutEid(tag, gst);
    if (!eid || !HostGlue(tag, f.bottle, f.c)) return;
    bool early = false;
    OnGameThread([&] { early = harness::session_runtime::Session().IsSlotWorldReady(2); });
    if (early) {
        Decide(tag, RV::Outcome::Invalid, "client 2's world was ready before the fixture stood");
        return;
    }
    UE_LOGI("joint-drill: HOST the join fixture stands (weld, strut eid %u, glue); client 2 not ready yet", eid);
    if (!WaitGT("client 2's world-ready", kJoinSec, [] { return harness::session_runtime::Session().IsSlotWorldReady(2); }, false)) {
        Decide(tag, RV::Outcome::Invalid, "client 2 never reached world-ready");
        return;
    }
    // The join's replay ran at the ready edge, before this tick: the marker lands behind it.
    SendMark(kJoined, 2);
    PS::Mark("placed2", FixtureText(f) + " " + std::to_string(eid));
    std::string said;
    if (!Await(tag, "got2", kStepSec * 2, said)) return;
    int welded = -1, tied = -1, points = -1;
    if (sscanf_s(said.c_str(), "%d %d %d", &welded, &tied, &points) != 3) {
        Decide(tag, RV::Outcome::Invalid, "client 2's report '%s' does not parse", said.c_str());
        return;
    }
    if (welded != 1) Decide(tag, RV::Outcome::Fail, "the joiner holds no copy of the host's weld");
    else if (tied != 1) Decide(tag, RV::Outcome::Fail, "the joiner's copy of the host's strut is not tied");
    else if (points < 1) Decide(tag, RV::Outcome::Fail, "the joiner holds no copy of the host's glue point");
    else Decide(tag, RV::Outcome::Pass, "the joiner holds the host's weld, its strut tied and its glue point");
}

void Forged(const char* tag) {
    Fixture f;
    if (!HostStart(tag, f, 2, false)) return;
    std::string text;
    if (!Await(tag, "away", kWalkSec, text)) return;
    // The judge measures from the client's puppet here: the asks are forged once that body stands past what it allows.
    if (!WaitGT("the client's puppet far from block B", kStepSec, [&] {
            coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
            ue_wrap::FVector at{}, b{};
            void* const p = PropOf(f.b);
            return rp && rp->valid() && rp->GetActor() && p && ue_wrap::engine::TryGetActorLocation(rp->GetActor(), at) &&
                   ue_wrap::engine::TryGetActorLocation(p, b) && Dist3(at, b) >= kMinAwayCm;
        }, false)) {
        Decide(tag, RV::Outcome::Invalid, "the client's puppet did not stand far from block B on the host");
        return;
    }
    const uint32_t marks = MarksNow();
    const JS::Counts c0 = Counts();
    PS::Mark("go");
    if (!AwaitMark(tag, kForged, marks, kStepSec) || !AwaitDrained(tag)) return;
    const JS::Counts c1 = Counts();
    void* weld = nullptr;
    void* gst = nullptr;
    OnGameThread([&] {
        weld = WeldBetween(PropOf(f.a), PropOf(f.b));
        gst = StrutOf(PropOf(f.a), PropOf(f.b));
    });
    auto d = [&](JS::Why w) { return c1.why[static_cast<int>(w)] - c0.why[static_cast<int>(w)]; };
    int points = 0;
    OnGameThread([&] { points = PointsOn(PropOf(f.a)); });
    if (weld || gst || points || c1.welds != c0.welds || c1.glues != c0.glues) {
        Decide(tag, RV::Outcome::Fail, "a forged ask ran on the host (weld %d, strut %d, points %d)", weld ? 1 : 0, gst ? 1 : 0, points);
        return;
    }
    if (d(JS::Why::BadField) != 4 || d(JS::Why::NoProp) != 1 || d(JS::Why::OutOfReach) != 1 || d(JS::Why::NoMaker) != 1 ||
        d(JS::Why::NoBottle) != 1) {
        Decide(tag, RV::Outcome::Fail, "the forged asks were refused as field %u, prop %u, reach %u, maker %u, bottle %u (wanted 4, 1, 1, 1, 1)",
               d(JS::Why::BadField), d(JS::Why::NoProp), d(JS::Why::OutOfReach), d(JS::Why::NoMaker), d(JS::Why::NoBottle));
        for (int w = 0; w < static_cast<int>(JS::Why::Count); ++w)
            if (c1.why[w] != c0.why[w]) UE_LOGI("joint-drill: HOST refused %u: %s", c1.why[w] - c0.why[w], JS::WhyName(static_cast<JS::Why>(w)));
        return;
    }
    Decide(tag, RV::Outcome::Pass, "every forged ask was refused for its reason and nothing was made");
}

}  // namespace

void RunHost(Arm arm) {
    const char* const tag = TagOf(arm);
    switch (arm) {
    case Arm::Weld:   Weld(tag); break;
    case Arm::Strut:  Strut(tag); break;
    case Arm::Glue:   Glue(tag); break;
    case Arm::Bottle: Bottle(tag); break;
    case Arm::Join:   Join(tag); break;
    case Arm::Forged: Forged(tag); break;
    case Arm::Off:    break;
    }
    UE_LOGI("joint-drill: HOST %s done", tag);
}

}  // namespace harness::autotest::joint_drill

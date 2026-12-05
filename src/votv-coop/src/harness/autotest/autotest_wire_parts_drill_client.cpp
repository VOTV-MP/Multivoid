// harness/autotest/autotest_wire_parts_drill_client.cpp -- TEST-ONLY: the wire parts drill's clients (see
// autotest_wire_parts_drill.cpp). Client 1 reads its copies at the host's marker behind the host's words, after its own
// lane has ticked (the replay runs once a tick), and walks onto the beam with the director. Client 2 is the join arm's
// joiner.

#include "harness/autotest.h"
#include "disc_drills.h"      // co-located private headers (src tree, not include/)
#include "gt_wait.h"
#include "autotest_wire_parts_drill_detail.h"
#include "harness/autotest/meet.h"
#include "harness/autotest/peer_signal.h"

#include "coop/player/players_registry.h"
#include "coop/props/wire_sync.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <cstdio>
#include <string>

namespace harness::autotest::wire_parts_drill {

namespace E  = ue_wrap::engine;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace WS = coop::wire_sync;
namespace WD = wire_drill;
using disc_drill::OnGameThread;

namespace {

void Got(const char* name, int a, int b, int c) {
    char t[48];
    std::snprintf(t, sizeof(t), "%d %d %d", a, b, c);
    PS::Mark(name, t);
}

// The client's part in the arm is over: it waits for the host's verdict, which ends every peer's run.
void AwaitEnd(int seconds = kStepSec) {
    std::string end;
    PS::WaitFor("the host's verdict", seconds, [&] { return PS::Peek("end", end); }, false);
}

void Parts(const char* tag) {
    Fixture f;
    if (!ClientStart(tag, f)) return;
    const uint32_t since = WD::MarksNow();
    if (!WD::AwaitMark(tag, kPowered, since, kStepSec)) return;
    // The host's edges on came before the marker; the replay runs them at this lane's next ticks.
    if (!AwaitTicks(tag, 3)) return;
    int piston = -1, motor = -1;
    OnGameThread([&] {
        piston = BoolField(WD::PropOf(f.piston), L"active");
        motor = BoolField(WD::PropOf(f.motor), L"active");
    });
    int slid = 0;
    if (piston == 1)
        slid = WaitGT("the client's piston slid out", 30, [&] { return FloatField(WD::PropOf(f.piston), L"alpha") >= kSlidAlpha; }, false) ? 1 : 0;
    UE_LOGI("wire-parts-drill: CLIENT piston active=%d motor active=%d slid=%d", piston, motor, slid);
    Got("got", piston, motor, slid);
    AwaitEnd();
}

void Gun(const char* tag) {
    Fixture f;
    if (!ClientStart(tag, f)) return;
    const uint32_t since = WD::MarksNow();
    if (!WD::AwaitMark(tag, kShotSent, since, kStepSec)) return;
    int shots = 0;
    OnGameThread([&] { shots = ShotsHere(); });
    UE_LOGI("wire-parts-drill: CLIENT %d shot mirrors here", shots);
    Got("got", shots, 0, 0);
    AwaitEnd();
}

void Beam(const char* tag) {
    Fixture f;
    if (!ClientStart(tag, f)) return;
    std::string text;
    if (!WD::Await(tag, "linked", kStepSec, text)) return;
    ue_wrap::FVector at{};
    bool read = false;
    OnGameThread([&] {
        void* const beam = WD::PropOf(f.beamA);
        read = beam && E::TryGetActorLocation(beam, at);
    });
    if (!read || !meet::WalkToPoint(tag, at, kOnBeamCm, "the first beam")) {
        WD::Decide(tag, RV::Outcome::Invalid, "the walk onto the first beam did not arrive");
        return;
    }
    const uint32_t since = WD::MarksNow();
    PS::Mark("onbeam");
    if (!WD::AwaitMark(tag, kTpDone, since, kStepSec)) return;
    float dist = -1.f;
    OnGameThread([&] {
        void* const me = coop::players::Registry::Get().Local();
        void* const beamB = WD::PropOf(f.beamB);
        ue_wrap::FVector m{}, b{};
        if (me && beamB && E::TryGetActorLocation(me, m) && E::TryGetActorLocation(beamB, b)) dist = WD::Dist3(m, b);
    });
    UE_LOGI("wire-parts-drill: CLIENT stands %.0f cm from the far beam", dist);
    Got("got", dist >= 0.f && dist <= kArrivedCm ? 1 : 0, static_cast<int>(dist), 0);
    AwaitEnd();
}

}  // namespace

void RunClient(Arm arm) {
    const char* const tag = TagOf(arm);
    switch (arm) {
    case Arm::Parts: Parts(tag); break;
    case Arm::Gun:   Gun(tag); break;
    case Arm::Beam:  Beam(tag); break;
    case Arm::Join: {   // client 1 stands by while client 2 joins
        Fixture f;
        if (ClientStart(tag, f)) AwaitEnd(kJoinSec);
        break;
    }
    case Arm::Off: break;
    }
    UE_LOGI("wire-parts-drill: CLIENT %s done", tag);
}

void RunJoiner() {
    const char* const tag = TagOf(Arm::Join);
    std::string text;
    if (!WD::Await(tag, "placed2", kJoinSec, text)) return;
    Fixture f;
    if (!ParseFixture(text, f)) {
        WD::Decide(tag, RV::Outcome::Invalid, "the host's placed2 text '%s' does not parse", text.c_str());
        return;
    }
    if (!WD::AwaitMark(tag, kJoined, 0, kStepSec)) return;
    if (!WaitGT("the joiner's copy of the piston", 60, [&] { return WD::PropOf(f.piston) != nullptr; }, false)) {
        WD::Decide(tag, RV::Outcome::Invalid, "the joiner's copy of the piston did not come");
        return;
    }
    if (!AwaitTicks(tag, 3)) return;
    int told = 0, active = -1;
    OnGameThread([&] {
        told = WS::PartShown(f.piston) ? 1 : 0;
        active = BoolField(WD::PropOf(f.piston), L"active");
    });
    UE_LOGI("wire-parts-drill: JOINER piston told=%d active=%d", told, active);
    Got("got2", told, active, 0);
}

}  // namespace harness::autotest::wire_parts_drill

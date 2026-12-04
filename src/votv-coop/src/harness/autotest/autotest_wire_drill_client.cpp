// harness/autotest/autotest_wire_drill_client.cpp -- TEST-ONLY: the wire drill's clients (see autotest_wire_drill.cpp).
// Client 1 runs each verb as its player's own on its copies (the wire tool's attach calls, the action menu, the spark's
// clicks with its view aimed by the director), checks the lane refused it there where it must, sends its marker behind
// the ask, and reads its copies at the host's marker behind the host's words. Client 2 is the join arm's joiner.

#include "harness/autotest.h"
#include "disc_drills.h"      // co-located private headers (src tree, not include/)
#include "gt_wait.h"
#include "autotest_wire_drill_detail.h"
#include "harness/autotest/meet.h"
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/dev/director/aim_fan.h"
#include "coop/dev/drill_hand.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/wire_sync.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <cstdio>
#include <cstring>
#include <string>

namespace harness::autotest::wire_drill {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace N  = coop::net;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace WS = coop::wire_sync;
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

void Draw(const char* tag) {
    Fixture f;
    if (!ClientStart(tag, f)) return;
    std::string text;
    if (!Await(tag, "go", kStepSec, text)) return;
    bool stood = false;
    OnGameThread([&] { stood = DrawWire(PropOf(f.battery), PropOf(f.bulb)) != nullptr; });
    if (stood) {
        Decide(tag, RV::Outcome::Fail, "the client's draw stood on its copy: it is taken down and asked");
        return;
    }
    const uint32_t since = MarksNow();
    SendMark(kDrawn);
    if (!AwaitMark(tag, kLit, since, kStepSec)) return;
    int wire = 0, lit = 0;
    OnGameThread([&] {
        wire = WireBetween(PropOf(f.battery), PropOf(f.bulb)) ? 1 : 0;
        lit = WS::PartShown(f.bulb) ? 1 : 0;
    });
    Got(wire, lit);
    AwaitEnd();
}

void Cut(const char* tag) {
    Fixture f;
    if (!ClientStart(tag, f)) return;
    std::string text;
    if (!Await(tag, "wired", kStepSec, text)) return;
    if (!WaitGT("the copy of the host's wire, its bulb lit", 60, [&] {
            return WireBetween(PropOf(f.battery), PropOf(f.bulb)) && WS::PartShown(f.bulb);
        }, false)) {
        Decide(tag, RV::Outcome::Invalid, "the client never held the host's lit wire");
        return;
    }
    PS::Mark("seen");
    if (!Await(tag, "go", kStepSec, text)) return;
    bool stands = false;
    OnGameThread([&] {
        void* const w = WireBetween(PropOf(f.battery), PropOf(f.bulb));
        Action(w, 4);
        stands = w && R::IsLive(w) && WireBetween(PropOf(f.battery), PropOf(f.bulb)) == w;
    });
    if (!stands) {
        Decide(tag, RV::Outcome::Fail, "the client's cut ran on its copy: it is refused there and asked");
        return;
    }
    const uint32_t since = MarksNow();
    SendMark(kCut);
    if (!AwaitMark(tag, kCutDone, since, kStepSec)) return;
    int gone = 0, dark = 0;
    OnGameThread([&] {
        gone = WireBetween(PropOf(f.battery), PropOf(f.bulb)) ? 0 : 1;
        dark = WS::PartShown(f.bulb) ? 0 : 1;
    });
    Got(gone, dark);
    AwaitEnd();
}

// The spark's own verb by the local player, as its mouse button ends it.
bool SparkVerb(const wchar_t* fn) {
    void* const spark = coop::hand_item::LocalHandActor();
    ue_wrap::ParamFrame f(spark ? R::FindDispatchFunctionCached(R::ClassOf(spark), fn) : nullptr);
    if (!f.valid()) return false;
    f.Set<void*>(L"player", coop::players::Registry::Get().Local());
    return ue_wrap::Call(spark, f);
}

void Spark(const char* tag) {
    Fixture f;
    if (!ClientStart(tag, f)) return;
    // The walk to the bulb, then the view turned until the player's own trace names it, held there through the clicks.
    ue_wrap::FVector at{};
    bool read = false;
    OnGameThread([&] {
        void* const bulb = PropOf(f.bulb);
        read = bulb && E::TryGetActorLocation(bulb, at);
    });
    if (!read || !meet::WalkToPoint(tag, at, kReachCm, "the bulb")) {
        Decide(tag, RV::Outcome::Invalid, "the walk to the bulb did not arrive");
        return;
    }
    // The spark in the hand once the walk is over: the director's walk empties the hand first.
    bool taken = false;
    OnGameThread([&] {
        void* const cdo = R::FindClassDefaultObject(L"prop_wireSpark_C");
        const int32_t on = cdo ? R::FindPropertyOffset(R::ClassOf(cdo), L"name") : -1;
        std::wstring row = L"wireSpark";
        if (on >= 0) row = R::ToString(*reinterpret_cast<R::FName*>(static_cast<char*>(cdo) + on));
        taken = coop::dev::drill_hand::TakeIntoHandNow(row.c_str(), L"prop_wireSpark_C");
    });
    if (!taken) {
        Decide(tag, RV::Outcome::Invalid, "the spark could not be put in the client's hand");
        return;
    }
    coop::director::AimFan fan;
    auto st = coop::director::AimFan::State::Working;
    WaitGT("the client's view on the bulb", 60, [&] {
        void* const me = coop::players::Registry::Get().Local();
        void* const bulb = PropOf(f.bulb);
        ue_wrap::FVector o{}, e{};
        if (!me || !bulb || !E::GetActorBounds(bulb, true, o, e)) return false;
        st = fan.Tick(me, o, E::ReadMainPlayerHitActor(me) == bulb);
        return st != coop::director::AimFan::State::Working;
    }, false);
    if (st != coop::director::AimFan::State::Aimed) {
        Decide(tag, RV::Outcome::Invalid, "the client's view never named the bulb (%d poses)", fan.Poses());
        return;
    }
    PS::Mark("armed");
    std::string text;
    if (!Await(tag, "go", kStepSec, text)) return;
    uint32_t on0 = 0;
    uint32_t since = MarksNow();
    OnGameThread([&] {
        on0 = WS::Read().partsOn;
        SparkVerb(L"playerHandUse_LMB");
    });
    SendMark(kSparked);
    if (!AwaitMark(tag, kSparkRun, since, kStepSec)) return;
    int once = 0;
    OnGameThread([&] { once = WS::Read().partsOn > on0 ? 1 : 0; });
    if (!Await(tag, "hold", kStepSec, text)) return;
    since = MarksNow();
    OnGameThread([&] { SparkVerb(L"playerHandUse_RMB"); });
    SendMark(kHeld);
    if (!AwaitMark(tag, kHeldLit, since, kStepSec)) return;
    int held = 0;
    OnGameThread([&] { held = WS::PartShown(f.bulb) ? 1 : 0; });
    if (!Await(tag, "release", kStepSec, text)) return;
    since = MarksNow();
    OnGameThread([&] { SparkVerb(L"playerHandRelease_RMB"); });
    SendMark(kLetGo);
    if (!AwaitMark(tag, kDark, since, kStepSec)) return;
    int dark = 0;
    OnGameThread([&] { dark = WS::PartShown(f.bulb) ? 0 : 1; });
    Got(once, held && dark ? 1 : 0);
    AwaitEnd();
}

void Button(const char* tag) {
    Fixture f;
    if (!ClientStart(tag, f)) return;
    std::string text;
    if (!Await(tag, "wired", kStepSec, text)) return;
    if (!WaitGT("the copy of the host's wire from the button", 60, [&] { return WireBetween(PropOf(f.button), PropOf(f.bulb)); }, false)) {
        Decide(tag, RV::Outcome::Invalid, "the client never held the host's wire from the button to the bulb");
        return;
    }
    PS::Mark("seen");
    if (!Await(tag, "go", kStepSec, text)) return;
    uint32_t on0 = 0;
    const uint32_t since = MarksNow();
    OnGameThread([&] {
        on0 = WS::Read().partsOn;
        Action(PropOf(f.button), 4);
    });
    SendMark(kPressed);
    if (!AwaitMark(tag, kPressLit, since, kStepSec)) return;
    int lit = 0;
    OnGameThread([&] { lit = WS::Read().partsOn > on0 ? 1 : 0; });
    Got(lit, 0);
    AwaitEnd();
}

void Switch(const char* tag) {
    Fixture f;
    if (!ClientStart(tag, f)) return;
    std::string text;
    if (!Await(tag, "go", kStepSec, text)) return;
    int before = -1, after = -1;
    OnGameThread([&] {
        void* const sw = PropOf(f.sw);
        before = Active(sw);
        Action(sw, 5);
        after = Active(sw);
    });
    if (before < 0 || after != before) {
        Decide(tag, RV::Outcome::Fail, "the client's flip ran on its copy (%d to %d): it is refused there and asked", before, after);
        return;
    }
    const uint32_t since = MarksNow();
    SendMark(kFlipped);
    if (!AwaitMark(tag, kFlipDone, since, kStepSec)) return;
    int copy = -1;
    OnGameThread([&] { copy = Active(PropOf(f.sw)); });
    Got(copy, 0);
    AwaitEnd();
}

// The forged arm's walk away from the switch: the director to a navmesh point past what the judge allows.
bool WalkAway(const char* tag, uint32_t eid) {
    ue_wrap::FVector sw{}, goal{};
    bool read = false, found = false;
    OnGameThread([&] {
        void* const p = PropOf(eid);
        void* const me = coop::players::Registry::Get().Local();
        read = p && me && E::TryGetActorLocation(p, sw);
        const float dir[4][2] = {{1.f, 0.f}, {-1.f, 0.f}, {0.f, 1.f}, {0.f, -1.f}};
        for (const auto& d : dir) {
            ue_wrap::FVector at{};
            if (read && !found &&
                E::ProjectToNav(me, {sw.X + d[0] * kAwayCm, sw.Y + d[1] * kAwayCm, sw.Z}, {1000.f, 1000.f, 20000.f}, &at) &&
                Dist3(at, sw) >= kMinAwayCm + kStopSlackCm) {
                goal = at;
                found = true;
            }
        }
    });
    if (!read || !found) {
        Decide(tag, RV::Outcome::Invalid, "no navmesh point at least %.0f cm from the switch to walk to", kMinAwayCm + kStopSlackCm);
        return false;
    }
    if (!meet::WalkToPoint(tag, goal, kReachCm, "away from the switch")) {
        Decide(tag, RV::Outcome::Invalid, "the walk away from the switch did not arrive");
        return false;
    }
    float away = 0.f;
    OnGameThread([&] {
        ue_wrap::FVector at{};
        void* const me = coop::players::Registry::Get().Local();
        if (me && E::TryGetActorLocation(me, at)) away = Dist3(at, sw);
    });
    if (away < kMinAwayCm) {
        Decide(tag, RV::Outcome::Invalid, "the walk ended %.0f cm from the switch, short of %.0f", away, kMinAwayCm);
        return false;
    }
    char t[32];
    std::snprintf(t, sizeof(t), "%.0f", away);
    PS::Mark("away", t);
    return true;
}

void Forged(const char* tag) {
    Fixture f;
    if (!ClientStart(tag, f) || !WalkAway(tag, f.sw)) return;
    std::string text;
    if (!Await(tag, "go", kStepSec, text)) return;
    OnGameThread([&] {
        N::Session& s = harness::session_runtime::Session();
        N::WirePulsePayload p{};
        p.mode = N::kWirePulseButton;   // a press of the bulb, which is no button
        p.eid = f.bulb;
        s.SendReliable(N::ReliableKind::WirePulse, &p, sizeof(p));
        p = N::WirePulsePayload{};
        p.mode = N::kWirePulsePart;     // a spark on the bulb, the hand holding none
        p.eid = f.bulb;
        s.SendReliable(N::ReliableKind::WirePulse, &p, sizeof(p));
        p = N::WirePulsePayload{};
        p.mode = 9;                     // a mode past the last
        s.SendReliable(N::ReliableKind::WirePulse, &p, sizeof(p));
        N::WireAskPayload a{};
        a.a.kind = 7;                   // an end of no kind
        a.a.eid = f.bulb;
        a.b.kind = N::kWireEndProp;
        a.b.eid = f.bulb;
        s.SendReliable(N::ReliableKind::WireAsk, &a, sizeof(a));
        N::WireCutPayload c{};
        static const char kNoWire[] = "mvwire_no_such_wire";   // a cut of a wire the host never had
        std::memcpy(c.key, kNoWire, sizeof(kNoWire));
        s.SendReliable(N::ReliableKind::WireCut, &c, sizeof(c));
        p = N::WirePulsePayload{};
        p.mode = N::kWirePulseSwitch;   // a flip of the switch, from out of reach
        p.eid = f.sw;
        p.on = text == "1" ? 0 : 1;
        s.SendReliable(N::ReliableKind::WirePulse, &p, sizeof(p));
    });
    SendMark(kForged);
    AwaitEnd();
}

}  // namespace

void RunClient(Arm arm) {
    const char* const tag = TagOf(arm);
    switch (arm) {
    case Arm::Draw:   Draw(tag); break;
    case Arm::Cut:    Cut(tag); break;
    case Arm::Spark:  Spark(tag); break;
    case Arm::Button: Button(tag); break;
    case Arm::Switch: Switch(tag); break;
    case Arm::Forged: Forged(tag); break;
    case Arm::Join: {   // client 1 stands by while client 2 joins
        Fixture f;
        if (ClientStart(tag, f)) PS::WaitFor("the host's verdict", kJoinSec, [] { std::string e; return PS::Peek("end", e); }, false);
        break;
    }
    case Arm::Off: break;
    }
    UE_LOGI("wire-drill: CLIENT %s done", tag);
}

void RunJoiner() {
    const char* const tag = TagOf(Arm::Join);
    std::string text;
    if (!Await(tag, "placed2", kJoinSec, text)) return;
    Fixture f;
    if (!ParseFixture(text, f)) {
        Decide(tag, RV::Outcome::Invalid, "the host's placed2 text '%s' does not parse", text.c_str());
        return;
    }
    if (!AwaitMark(tag, kJoined, 0, kStepSec)) return;
    if (!WaitGT("the joiner's copies of the fixture", 60, [&] { return PropOf(f.battery) && PropOf(f.bulb) && PropOf(f.sw); }, false)) {
        Decide(tag, RV::Outcome::Invalid, "the joiner's copies of the fixture did not come");
        return;
    }
    int wire = 0, lit = 0, sw = -1;
    OnGameThread([&] {
        wire = WireBetween(PropOf(f.battery), PropOf(f.bulb)) ? 1 : 0;
        lit = WS::PartShown(f.bulb) ? 1 : 0;
        sw = Active(PropOf(f.sw));
    });
    char t[32];
    std::snprintf(t, sizeof(t), "%d %d %d", wire, lit, sw);
    PS::Mark("got2", t);
    UE_LOGI("wire-drill: JOINER read wire=%d lit=%d switch=%d", wire, lit, sw);
}

}  // namespace harness::autotest::wire_drill

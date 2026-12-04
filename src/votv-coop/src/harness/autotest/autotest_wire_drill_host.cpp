// harness/autotest/autotest_wire_drill_host.cpp -- TEST-ONLY: the wire drill's host (see autotest_wire_drill.cpp). It drops
// and wires the fixture, judges each client verb once the client's marker behind its ask has landed and the lane's queues
// are empty, and sends its own marker behind its words for the client's read. It says every PASS.

#include "harness/autotest.h"
#include "disc_drills.h"      // co-located private headers (src tree, not include/)
#include "gt_wait.h"
#include "autotest_wire_drill_detail.h"
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/wire_sync.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <cstdint>
#include <string>

namespace harness::autotest::wire_drill {

namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace WS = coop::wire_sync;
using disc_drill::OnGameThread;

namespace {

WS::Counts Counts() {
    WS::Counts c;
    OnGameThread([&] { c = WS::Read(); });
    return c;
}

// The host's wire from `a` to `b`, drawn as its player draws, and the bulb `lit` lights on its circuit (0: none waited).
bool HostWire(const char* tag, uint32_t a, uint32_t b, uint32_t lit) {
    void* wire = nullptr;
    OnGameThread([&] { wire = DrawWire(PropOf(a), PropOf(b)); });
    if (!wire) {
        Decide(tag, RV::Outcome::Invalid, "the host's wire from eid %u to eid %u did not stand", a, b);
        return false;
    }
    if (lit && !WaitGT("the host's bulb lit by its circuit", 30, [&] { return WS::PartShown(lit); }, false)) {
        Decide(tag, RV::Outcome::Invalid, "the host's bulb eid %u did not light on its own circuit", lit);
        return false;
    }
    return true;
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

void Draw(const char* tag) {
    Fixture f;
    if (!HostStart(tag, f, true, true, false, false)) return;
    const uint32_t marks = MarksNow();
    const WS::Counts c0 = Counts();
    PS::Mark("go");
    if (!AwaitMark(tag, kDrawn, marks, kStepSec) || !AwaitDrained(tag)) return;
    const WS::Counts c1 = Counts();
    if (c1.made == c0.made) {
        Decide(tag, RV::Outcome::Fail, "the drawn wire did not reach the host: no wire was made for it (refused %u)", c1.refused - c0.refused);
        return;
    }
    void* wire = nullptr;
    OnGameThread([&] { wire = WireBetween(PropOf(f.battery), PropOf(f.bulb)); });
    if (!wire) {
        Decide(tag, RV::Outcome::Fail, "the host made a wire for the client, but none runs from its battery to its bulb");
        return;
    }
    if (!WaitGT("the host's bulb lit", 30, [&] { return WS::PartShown(f.bulb); }, false)) {
        Decide(tag, RV::Outcome::Invalid, "the host's bulb did not light on the drawn wire");
        return;
    }
    SendMark(kLit);
    int haveWire = 0, lit = 0;
    if (!Report(tag, "got", haveWire, lit)) return;
    if (haveWire != 1) Decide(tag, RV::Outcome::Fail, "the client holds no copy of the host's wire from the battery to the bulb");
    else if (lit != 1) Decide(tag, RV::Outcome::Fail, "the client's bulb stayed dark while the host's was lit");
    else Decide(tag, RV::Outcome::Pass, "the client's draw was taken down and asked, the host made it, and the client holds the host's wire with its bulb lit");
}

void Cut(const char* tag) {
    Fixture f;
    if (!HostStart(tag, f, true, true, false, false)) return;
    if (!HostWire(tag, f.battery, f.bulb, f.bulb)) return;
    PS::Mark("wired");
    std::string text;
    if (!Await(tag, "seen", kStepSec, text)) return;
    const uint32_t marks = MarksNow();
    PS::Mark("go");
    if (!AwaitMark(tag, kCut, marks, kStepSec) || !AwaitDrained(tag)) return;
    void* wire = nullptr;
    OnGameThread([&] { wire = WireBetween(PropOf(f.battery), PropOf(f.bulb)); });
    if (wire) {
        Decide(tag, RV::Outcome::Fail, "the client's cut did not reach the host: its wire still stands");
        return;
    }
    if (!WaitGT("the host's bulb out", 30, [&] { return !WS::PartShown(f.bulb); }, false)) {
        Decide(tag, RV::Outcome::Invalid, "the host's bulb stayed lit with its wire cut");
        return;
    }
    SendMark(kCutDone);
    int gone = 0, dark = 0;
    if (!Report(tag, "got", gone, dark)) return;
    if (gone != 1) Decide(tag, RV::Outcome::Fail, "the client's copy of the wire stands after the host's cut");
    else if (dark != 1) Decide(tag, RV::Outcome::Fail, "the client's bulb stayed lit after the host's cut");
    else Decide(tag, RV::Outcome::Pass, "the client's cut was refused on its copy and asked, the host cut its wire, and the client's wire and light went with it");
}

void Spark(const char* tag) {
    Fixture f;
    if (!HostStart(tag, f, false, true, false, false)) return;
    std::string text;
    if (!Await(tag, "armed", kStepSec, text)) return;
    if (!WaitGT("the client's spark in its hand on the host", 30, [] { return coop::hand_item::HeldClassIsA(1, L"prop_wireSpark_C"); }, false)) {
        Decide(tag, RV::Outcome::Invalid, "the host never saw the client's spark in its hand");
        return;
    }
    // Once.
    uint32_t marks = MarksNow();
    WS::Counts c0 = Counts();
    PS::Mark("go");
    if (!AwaitMark(tag, kSparked, marks, kStepSec) || !AwaitDrained(tag)) return;
    WS::Counts c1 = Counts();
    if (c1.pulses == c0.pulses) {
        Decide(tag, RV::Outcome::Fail, "the client's spark did not reach the host's circuit (refused %u)", c1.refused - c0.refused);
        return;
    }
    if (!WaitGT("the host's bulb's edge on", 30, [&] { return WS::Read().partsOn > c0.partsOn; }, false)) {
        Decide(tag, RV::Outcome::Invalid, "the host's bulb sent no edge on for the spark");
        return;
    }
    SendMark(kSparkRun);
    // Held.
    marks = MarksNow();
    c0 = Counts();
    PS::Mark("hold");
    if (!AwaitMark(tag, kHeld, marks, kStepSec) || !AwaitDrained(tag)) return;
    if (Counts().pulses == c0.pulses) {
        Decide(tag, RV::Outcome::Fail, "the client's held spark did not reach the host's circuit");
        return;
    }
    if (!WaitGT("the host's bulb lit under the held spark", 30, [&] { return WS::PartShown(f.bulb); }, false)) {
        Decide(tag, RV::Outcome::Fail, "the host ran the client's hold but its bulb did not stay lit");
        return;
    }
    SendMark(kHeldLit);
    // Let go.
    marks = MarksNow();
    PS::Mark("release");
    if (!AwaitMark(tag, kLetGo, marks, kStepSec) || !AwaitDrained(tag)) return;
    if (!WaitGT("the host's bulb dark after the let-go", 30, [&] { return !WS::PartShown(f.bulb); }, false)) {
        Decide(tag, RV::Outcome::Fail, "the host's bulb stayed lit after the client let its spark go");
        return;
    }
    SendMark(kDark);
    int once = 0, held = 0;
    if (!Report(tag, "got", once, held)) return;
    if (once != 1) Decide(tag, RV::Outcome::Fail, "the client's bulb never lit for its spark");
    else if (held != 1) Decide(tag, RV::Outcome::Fail, "the client's bulb did not follow the held spark (lit while held, dark after)");
    else Decide(tag, RV::Outcome::Pass, "the client's spark, held spark and let-go ran on the host's circuit and its bulb followed each");
}

void Button(const char* tag) {
    Fixture f;
    if (!HostStart(tag, f, false, true, true, false)) return;
    if (!HostWire(tag, f.button, f.bulb, 0)) return;
    PS::Mark("wired");
    std::string text;
    if (!Await(tag, "seen", kStepSec, text)) return;
    const uint32_t marks = MarksNow();
    const WS::Counts c0 = Counts();
    PS::Mark("go");
    if (!AwaitMark(tag, kPressed, marks, kStepSec) || !AwaitDrained(tag)) return;
    if (Counts().pulses == c0.pulses) {
        Decide(tag, RV::Outcome::Fail, "the client's button press did not reach the host");
        return;
    }
    if (!WaitGT("the host's bulb's edge on", 30, [&] { return WS::Read().partsOn > c0.partsOn; }, false)) {
        Decide(tag, RV::Outcome::Invalid, "the host ran the press but its bulb sent no edge on");
        return;
    }
    SendMark(kPressLit);
    int lit = 0, unused = 0;
    if (!Report(tag, "got", lit, unused)) return;
    if (lit != 1) Decide(tag, RV::Outcome::Fail, "the client's bulb never lit for its press");
    else Decide(tag, RV::Outcome::Pass, "the client's button press was refused on its copy and asked, the host ran it, and the client's bulb lit");
}

void Switch(const char* tag) {
    Fixture f;
    if (!HostStart(tag, f, false, false, false, true)) return;
    int was = -1;
    OnGameThread([&] { was = Active(PropOf(f.sw)); });
    if (was < 0) {
        Decide(tag, RV::Outcome::Invalid, "the host's switch does not read");
        return;
    }
    const uint32_t marks = MarksNow();
    PS::Mark("go");
    if (!AwaitMark(tag, kFlipped, marks, kStepSec) || !AwaitDrained(tag)) return;
    int now = -1;
    OnGameThread([&] { now = Active(PropOf(f.sw)); });
    if (now != 1 - was) {
        Decide(tag, RV::Outcome::Fail, "the client's flip did not reach the host: its switch reads %d, as before", now);
        return;
    }
    SendMark(kFlipDone);
    int copy = 0, unused = 0;
    if (!Report(tag, "got", copy, unused)) return;
    if (copy != now) Decide(tag, RV::Outcome::Fail, "the host's switch reads %d and the client's copy %d", now, copy);
    else Decide(tag, RV::Outcome::Pass, "the client's flip was refused on its copy and asked, the host flipped its switch, and the copy followed");
}

void Join(const char* tag) {
    Fixture f;
    if (!HostStart(tag, f, true, true, false, true)) return;
    if (!HostWire(tag, f.battery, f.bulb, f.bulb)) return;
    int on = -1, was = -1;
    bool ran = false;
    OnGameThread([&] {
        was = Active(PropOf(f.sw));
        ran = Action(PropOf(f.sw), 5);
        on = Active(PropOf(f.sw));
    });
    if (was < 0 || on != 1 - was) {
        Decide(tag, RV::Outcome::Invalid, "the host's switch did not flip (reads %d, was %d, ran=%d)", on, was, ran ? 1 : 0);
        return;
    }
    bool early = false;
    OnGameThread([&] { early = harness::session_runtime::Session().IsSlotWorldReady(2); });
    if (early) {
        Decide(tag, RV::Outcome::Invalid, "client 2's world was ready before the fixture stood");
        return;
    }
    UE_LOGI("wire-drill: HOST the join fixture stands (bulb lit, switch on); client 2 not ready yet");
    if (!WaitGT("client 2's world-ready", kJoinSec, [] { return harness::session_runtime::Session().IsSlotWorldReady(2); }, false)) {
        Decide(tag, RV::Outcome::Invalid, "client 2 never reached world-ready");
        return;
    }
    // The join's replay ran at the ready edge, before this tick: the marker lands behind it.
    SendMark(kJoined, 2);
    PS::Mark("placed2", FixtureText(f));
    int wire = 0, lit = 0;
    std::string said;
    if (!Await(tag, "got2", kStepSec * 2, said)) return;
    int sw = -1;
    if (sscanf_s(said.c_str(), "%d %d %d", &wire, &lit, &sw) != 3) {
        Decide(tag, RV::Outcome::Invalid, "client 2's report '%s' does not parse", said.c_str());
        return;
    }
    if (wire != 1) Decide(tag, RV::Outcome::Fail, "the joiner holds no copy of the host's wire");
    else if (lit != 1) Decide(tag, RV::Outcome::Fail, "the joiner's bulb is dark while the host's is lit");
    else if (sw != on) Decide(tag, RV::Outcome::Fail, "the joiner's switch reads %d while the host's reads %d", sw, on);
    else Decide(tag, RV::Outcome::Pass, "the joiner holds the host's wire, its bulb lit and its switch flipped from its default as the host's");
}

void Forged(const char* tag) {
    Fixture f;
    if (!HostStart(tag, f, false, true, false, true)) return;
    std::string text;
    if (!Await(tag, "away", kWalkSec, text)) return;
    // The judge measures from the client's puppet here: the asks are forged once that body stands past what it allows.
    if (!WaitGT("the client's puppet far from the switch", kStepSec, [&] {
            coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
            ue_wrap::FVector at{}, sw{};
            void* const s = PropOf(f.sw);
            return rp && rp->valid() && rp->GetActor() && s && ue_wrap::engine::TryGetActorLocation(rp->GetActor(), at) &&
                   ue_wrap::engine::TryGetActorLocation(s, sw) && Dist3(at, sw) >= kMinAwayCm;
        }, false)) {
        Decide(tag, RV::Outcome::Invalid, "the client's puppet did not stand far from the switch on the host");
        return;
    }
    const uint32_t marks = MarksNow();
    const WS::Counts c0 = Counts();
    int was = -1;
    OnGameThread([&] { was = Active(PropOf(f.sw)); });
    PS::Mark("go", std::to_string(was));
    if (!AwaitMark(tag, kForged, marks, kStepSec) || !AwaitDrained(tag)) return;
    const WS::Counts c1 = Counts();
    int on = -1;
    OnGameThread([&] { on = Active(PropOf(f.sw)); });
    auto d = [&](WS::Why w) { return c1.why[static_cast<int>(w)] - c0.why[static_cast<int>(w)]; };
    if (on != was || c1.pulses != c0.pulses) {
        Decide(tag, RV::Outcome::Fail, "a forged ask ran on the host (switch %d to %d, %u run)", was, on, c1.pulses - c0.pulses);
        return;
    }
    if (d(WS::Why::WrongKind) != 1 || d(WS::Why::NoSpark) != 1 || d(WS::Why::BadField) != 2 || d(WS::Why::NoWire) != 1 ||
        d(WS::Why::OutOfReach) != 1) {
        Decide(tag, RV::Outcome::Fail, "the forged asks were refused as kind %u, spark %u, field %u, wire %u, reach %u (wanted 1, 1, 2, 1, 1)",
               d(WS::Why::WrongKind), d(WS::Why::NoSpark), d(WS::Why::BadField), d(WS::Why::NoWire), d(WS::Why::OutOfReach));
        for (int w = 0; w < static_cast<int>(WS::Why::Count); ++w)
            if (c1.why[w] != c0.why[w]) UE_LOGI("wire-drill: HOST refused %u: %s", c1.why[w] - c0.why[w], WS::WhyName(static_cast<WS::Why>(w)));
        return;
    }
    if (c1.answered == c0.answered) {
        Decide(tag, RV::Outcome::Fail, "the far switch's refused flip was not answered with the host's state");
        return;
    }
    Decide(tag, RV::Outcome::Pass, "every forged ask was refused for its reason, the far flip answered with the host's state, and nothing ran");
}

}  // namespace

void RunHost(Arm arm) {
    const char* const tag = TagOf(arm);
    switch (arm) {
    case Arm::Draw:   Draw(tag); break;
    case Arm::Cut:    Cut(tag); break;
    case Arm::Spark:  Spark(tag); break;
    case Arm::Button: Button(tag); break;
    case Arm::Switch: Switch(tag); break;
    case Arm::Join:   Join(tag); break;
    case Arm::Forged: Forged(tag); break;
    case Arm::Off:    break;
    }
    UE_LOGI("wire-drill: HOST %s done", tag);
}

}  // namespace harness::autotest::wire_drill

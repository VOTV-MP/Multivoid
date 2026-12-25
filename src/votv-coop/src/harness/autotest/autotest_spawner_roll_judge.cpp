// harness/autotest/autotest_spawner_roll_judge.cpp -- TEST-ONLY: the spawner roll drill's judge arm.
//
// The client sends four intents no honest game sends: a stick 200 m off, a crystal on a day before any is rolled, a
// product the table lacks and a stick whose pad is not zero. The host must refuse each for its own reason and make
// nothing at any of the places. The arm ends when the host has accounted for all four, by a refusal for one of the three
// reasons or by a thing standing at a forged place, so that a red arm ends on what the host made.

#include "harness/autotest.h"
#include "harness/autotest/peer_signal.h"
#include "spawner_roll_drill.h"  // co-located private header
#include "harness/session_runtime.h"

#include "coop/dev/set_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/world/spawner_roll_intent.h"
#include "ue_wrap/engine/engine.h"

#include <cstdint>
#include <sstream>
#include <string>
#include <vector>

namespace harness::autotest::spawner_roll {
namespace {

namespace E = ue_wrap::engine;
namespace PS = harness::autotest::peer_signal;
namespace SI = coop::spawner_roll_intent;
using coop::net::RollProduct;

// The day set_clock is given, one higher than the number the cycle then holds: a day before any crystal is rolled.
constexpr int kJudgeDayShown = 5;

struct Refusals {
    uint64_t tooFar = 0, early = 0, bad = 0;
};

Refusals ReadRefusals() {
    const SI::Counters c = SI::Read();
    return {c.refused[SI::kTooFar], c.refused[SI::kTooEarly], c.refused[SI::kMalformed]};
}

// The forged places: the far stick's, the crystal's and the padded stick's.
struct Places {
    ue_wrap::FVector farStick{}, crystal{}, pad{};
};

// How many things of the forged classes stand at the forged places. Game thread.
size_t StandingAt(const Places& p) {
    std::vector<void*> found;
    DropsNear(L"prop_stick_C", p.farStick, found);
    size_t n = found.size();
    DropsNear(L"prop_crystal_C", p.crystal, found);
    n += found.size();
    DropsNear(L"prop_stick_C", p.pad, found);
    return n + found.size();
}

void Send(uint8_t product, const ue_wrap::FVector& at, uint8_t pad) {
    coop::net::SpawnerRollIntentPayload p{at.X, at.Y, at.Z, product, {pad, 0, 0}};
    harness::session_runtime::Session().SendReliable(coop::net::ReliableKind::SpawnerRollIntent, &p, sizeof(p));
}

bool HostJudge() {
    OnGameThread([] { coop::dev::set_clock::SetClock(kJudgeDayShown, 12, 0); });
    PS::Mark("roll-a6-go");
    std::string text;
    if (!AwaitPeer("roll-a6-places", text)) return false;
    std::istringstream in(text);
    Places p;
    if (!(in >> p.farStick.X >> p.farStick.Y >> p.farStick.Z >> p.crystal.X >> p.crystal.Y >> p.crystal.Z >>
          p.pad.X >> p.pad.Y >> p.pad.Z)) {
        Invalid("the client's word of its forged places did not read: '%s'", text.c_str());
        return false;
    }
    Refusals before;
    size_t stood = 0;
    OnGameThread([&] {
        before = ReadRefusals();
        stood = StandingAt(p);
    });
    PS::Mark("roll-a6-send");
    if (!WaitWorld("the host accounting for the four forged intents", 60, [&] {
            const Refusals now = ReadRefusals();
            const uint64_t refused = (now.tooFar - before.tooFar) + (now.early - before.early) + (now.bad - before.bad);
            return refused + (StandingAt(p) - stood) >= 4;
        }))
        return false;
    OnGameThread([&] {
        const Refusals now = ReadRefusals();
        if (!Check(now.tooFar == before.tooFar + 1, "a stick 200 m off is refused as too far")) return;
        if (!Check(now.early == before.early + 1, "a crystal before its day is refused as too early")) return;
        if (!Check(now.bad == before.bad + 2, "an unknown product and a padded stick are refused as malformed")) return;
        Check(StandingAt(p) == stood, "nothing is made at a forged place");
    });
    if (Stopped()) return false;
    PS::Mark("roll-a6-done");
    return true;
}

bool ClientJudge() {
    if (!AwaitPeer("roll-a6-go")) return false;
    Places p;
    bool have = false;
    OnGameThread([&] {
        ue_wrap::FVector me{};
        if (!LocalPawn() || !E::TryGetActorLocation(LocalPawn(), me)) return;
        p.farStick = {me.X + 20000.f, me.Y, me.Z};
        p.crystal = {me.X, me.Y + 1500.f, me.Z};
        p.pad = {me.X, me.Y - 1500.f, me.Z};
        have = true;
    });
    if (!have) {
        Invalid("this client's body could not be read");
        return false;
    }
    PS::Mark("roll-a6-places", Text(p.farStick) + " " + Text(p.crystal) + " " + Text(p.pad));
    if (!AwaitPeer("roll-a6-send")) return false;
    OnGameThread([&] {
        Send(static_cast<uint8_t>(RollProduct::Stick), p.farStick, 0);
        Send(static_cast<uint8_t>(RollProduct::Crystal), p.crystal, 0);
        Send(99, p.pad, 0);
        Send(static_cast<uint8_t>(RollProduct::Stick), p.pad, 1);
    });
    return AwaitPeer("roll-a6-done");
}

}  // namespace

bool JudgeArm() { return IsClientRole() ? ClientJudge() : HostJudge(); }

}  // namespace harness::autotest::spawner_roll

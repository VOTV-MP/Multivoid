// coop/dev/two_hands_drill_host.cpp -- see coop/dev/two_hands_drill.h: the host's judge. It keeps the two hands' newest
// poses of the held lid, samples its own copy against them, and after the verdict reads the copy as each hand lets go.

#include "two_hands_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/interactables/interactable_sync.h"
#include "coop/net/session.h"
#include "coop/props/remote_prop.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_physics.h"

#include <chrono>
#include <cstdint>
#include <string>

namespace coop::dev::two_hands_drill::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace RV = coop::rig_verdict;
namespace RP = coop::remote_prop;
using Clock = std::chrono::steady_clock;

constexpr uint32_t kMorePoses  = 30;    // the poses waited for past an edge
constexpr float    kApartDeg   = 15.f;  // the two hands this far apart can be told apart in the copy
constexpr int      kSamples    = 60;
constexpr int      kAgainstMax = 5;     // this many samples not nearer the moving hand fail the run at once
constexpr int      kCloseTicks = 600;   // ticks in a row the two hands stand too close to tell apart
constexpr auto     kRunBound   = std::chrono::seconds(900);   // both guests in the world and no verdict: INVALID
constexpr auto     kLegBound   = std::chrono::seconds(60);    // the leg after the verdict is left unmeasured

enum class Phase : uint8_t { Hold, Swing, Gather, Sample, MovingOff, StillOff, Done };

struct Hand {
    ue_wrap::FRotator rot{};   // the newest pose of the held lid
    uint32_t          poses = 0;
};

struct Angles { float moving = 0.f, still = 0.f; };   // the copy's angle to each hand's newest pose

struct State {
    Phase                 phase = Phase::Hold;
    ue_wrap::CachedObjRef lid;
    Hand                  hand[kStillSlot + 1];   // by slot
    bool                  joined[kStillSlot + 1] = {};
    bool                  bounded = false, marked = false;
    Clock::time_point     since{};                // what the running bound counts from
    uint32_t              mark = 0;               // the pose count a wait began at
    int                   samples = 0, against = 0, closeTicks = 0;
    Angles                first, worst, last;
    unsigned              tick = 0;
};
State g;

void Done() {
    g.phase = Phase::Done;
    UE_LOGI("[TWO-HANDS] host DONE");
}

// The run's verdict. An INVALID the host found itself is told to the hands; one it heard from them they already have.
void Decide(RV::Outcome outcome, const std::string& why, bool tell) {
    RV::Say(kTag, outcome, "%s", why.c_str());
    if (outcome == RV::Outcome::Invalid) {
        if (tell) Say("invalid host: " + why);
        g.phase = Phase::Done;
        return;
    }
    Say(outcome == RV::Outcome::Pass ? "verdict PASS" : "verdict FAIL");
    g.phase = Phase::MovingOff;
    g.since = Clock::now();
}

void Invalid(const std::string& why) { Decide(RV::Outcome::Invalid, why, /*tell=*/true); }

void JudgeSamples() {
    UE_LOGI("[TWO-HANDS] host %d sample(s), angle to the moving / the still hand: first %.1f / %.1f, worst %.1f / %.1f, "
            "last %.1f / %.1f deg", g.samples, g.first.moving, g.first.still, g.worst.moving, g.worst.still,
            g.last.moving, g.last.still);
    const std::string count = std::to_string(g.against) + " of " + std::to_string(g.samples) + " samples";
    if (g.against == 0) Decide(RV::Outcome::Pass, "every sample is nearer the moving hand (" + count + " were not)", false);
    else Decide(RV::Outcome::Fail, count + " are not nearer the moving hand", false);
}

void TickSample() {
    void* const lid = g.lid.Get();
    if (!lid) { Invalid("the lid is gone"); return; }
    const Hand& moving = g.hand[kMovingSlot];
    const Hand& still = g.hand[kStillSlot];
    if (!moving.poses || !still.poses) return;
    if (E::RotatorAngleDeg(moving.rot, still.rot) < kApartDeg) {
        if (++g.closeTicks >= kCloseTicks) Invalid("the two hands stood within 15 deg of each other for 600 ticks");
        return;
    }
    g.closeTicks = 0;
    ue_wrap::FRotator at{};
    if (!RP::IsDrivenBy(lid, kMovingSlot) || !RP::IsDrivenBy(lid, kStillSlot) || !E::TryGetActorRotation(lid, at)) return;
    const Angles a{E::RotatorAngleDeg(at, moving.rot), E::RotatorAngleDeg(at, still.rot)};
    if (g.samples == 0) g.first = g.worst = a;
    else if (a.moving - a.still > g.worst.moving - g.worst.still) g.worst = a;
    g.last = a;
    ++g.samples;
    if (!(a.moving < a.still)) ++g.against;
    if (g.against >= kAgainstMax || g.samples >= kSamples) JudgeSamples();
}

// The leg after the verdict, with no verdict of its own: the moving hand has let go, then the still one.
void TickLeg() {
    void* const lid = g.lid.Get();
    const bool late = Clock::now() - g.since > kLegBound;
    if (!lid || late) {
        UE_LOGI("[TWO-HANDS] host after the verdict: not measured (%s)", lid ? "a hand never let go" : "the lid is gone");
        if (g.phase == Phase::MovingOff) Say("let go");
        Done();
        return;
    }
    if (g.phase == Phase::MovingOff) {
        if (!g.marked) {
            if (RP::IsDrivenBy(lid, kMovingSlot)) return;
            g.marked = true;
            g.mark = g.hand[kStillSlot].poses;
        }
        if (g.hand[kStillSlot].poses < g.mark + kMorePoses) return;
        ue_wrap::FRotator at{};
        const bool read = E::TryGetActorRotation(lid, at);
        UE_LOGI("[TWO-HANDS] host the moving hand let go: the copy is %.1f deg from the still hand's pose%s",
                read ? E::RotatorAngleDeg(at, g.hand[kStillSlot].rot) : -1.f, read ? "" : " (unread)");
        Say("let go");
        g.phase = Phase::StillOff;
        g.since = Clock::now();
        return;
    }
    if (RP::IsDrivenBy(lid, kStillSlot)) return;
    void* const mesh = ue_wrap::prop::GetStaticMesh(lid);
    UE_LOGI("[TWO-HANDS] host the still hand let go: the copy simulates %d",
            mesh && E::IsComponentSimulatingPhysics(mesh) ? 1 : 0);
    Done();
}

}  // namespace

void HostTick(coop::net::Session& session) {
    if (g.phase == Phase::Done) return;
    const bool judging = g.phase < Phase::MovingOff;
    for (const int slot : {kMovingSlot, kStillSlot}) {
        if (session.IsSlotConnected(slot)) g.joined[slot] = true;
        else if (g.joined[slot]) {
            if (judging) {
                Invalid("slot " + std::to_string(slot) + " left");
            } else {
                UE_LOGI("[TWO-HANDS] host after the verdict: not measured (slot %d left)", slot);
                Done();
            }
            return;
        }
    }
    if (!judging) { TickLeg(); return; }
    const bool polled = g.tick++ % kPollTicks == 0;
    std::string why;
    if (polled && HeardRest("invalid ", &why)) { Decide(RV::Outcome::Invalid, why, /*tell=*/false); return; }
    if (!g.bounded && session.IsSlotWorldReady(kMovingSlot) && session.IsSlotWorldReady(kStillSlot)) {
        g.bounded = true;
        g.since = Clock::now();
    }
    if (g.bounded && Clock::now() - g.since > kRunBound) {
        Invalid("no verdict within 900 s of both guests being in the world");
        return;
    }
    switch (g.phase) {
    case Phase::Hold: {
        std::string key;
        if (!polled || !HeardRest("hold ", &key)) return;
        g.lid.Set(coop::interactable_sync::ContainerActor(std::wstring(key.begin(), key.end())));
        if (!g.lid.Raw()) { Invalid("the held lid is not in the host's world"); return; }
        UE_LOGI("[TWO-HANDS] host judges lid key='%s'", key.c_str());
        g.phase = Phase::Swing;
        return;
    }
    case Phase::Swing:
        if (!polled || !Heard("swung")) return;
        g.mark = g.hand[kMovingSlot].poses;
        g.phase = Phase::Gather;
        return;
    case Phase::Gather:
        if (g.hand[kMovingSlot].poses >= g.mark + kMorePoses) g.phase = Phase::Sample;
        return;
    case Phase::Sample: TickSample(); return;
    case Phase::MovingOff:
    case Phase::StillOff:
    case Phase::Done:
        return;
    }
}

void HostReset() { g = State{}; }

void HostNotePose(int slot, const ue_wrap::FRotator& rot, void* actor) {
    if ((slot != kMovingSlot && slot != kStillSlot) || !actor || actor != g.lid.Raw()) return;
    g.hand[slot].rot = rot;
    ++g.hand[slot].poses;
}

}  // namespace coop::dev::two_hands_drill::detail

// coop/dev/two_hands_drill_host.cpp -- see coop/dev/two_hands_drill.h: the host's judge. It says "go" once both hands
// have aimed, keeps their newest poses of the held lid, samples its own copy against them, and after a PASS reads the
// copy as each hand lets go.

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

#include <algorithm>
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
constexpr float    kStillDeg   = 5.f;   // the still hand's door turned this far since it was taken: it does not stand still
constexpr int      kSamples    = 60;
constexpr int      kCloseTicks = 600;   // ticks in a row the two hands stand too close to tell apart
constexpr auto     kRunBound   = std::chrono::seconds(900);   // both guests in the world and no verdict: INVALID
constexpr auto     kLegBound   = std::chrono::seconds(60);    // the leg after a PASS is left unmeasured

enum class Phase : uint8_t { Lid, Aimed, Swing, Gather, Sample, MovingOff, StillOff, Done };

struct Hand {
    ue_wrap::FRotator first{}, rot{};   // the first and the newest pose of the held lid
    uint32_t          poses = 0;
    float             maxStep = 0.f;   // the largest turn between two poses in a row while sampling
};

struct Angles { float moving = 0.f, still = 0.f; };   // the copy's angle to each hand's newest pose

struct State {
    Phase                 phase = Phase::Lid;
    ue_wrap::CachedObjRef lid;
    Hand                  hand[kStillSlot + 1];   // by slot
    bool                  joined[kStillSlot + 1] = {};
    bool                  bounded = false, marked = false;
    Clock::time_point     since{};                // what the running bound counts from
    uint32_t              mark = 0;               // the pose count a wait began at
    int                   samples = 0, closeTicks = 0;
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
    if (outcome == RV::Outcome::Fail) {
        Say("verdict FAIL");   // no leg after a FAIL: both hands let go on this word
        Done();
        return;
    }
    Say("verdict PASS");
    g.phase = Phase::MovingOff;
    g.since = Clock::now();
}

void Invalid(const std::string& why) { Decide(RV::Outcome::Invalid, why, /*tell=*/true); }

// `against`: the last sample is not nearer the moving hand.
void JudgeSamples(bool against) {
    UE_LOGI("[TWO-HANDS] host %d sample(s), angle to the moving / the still hand: first %.1f / %.1f, worst %.1f / %.1f, "
            "last %.1f / %.1f deg; the largest turn between two poses in a row while sampling: moving %.2f, still %.2f deg",
            g.samples, g.first.moving, g.first.still, g.worst.moving, g.worst.still, g.last.moving, g.last.still,
            g.hand[kMovingSlot].maxStep, g.hand[kStillSlot].maxStep);
    const std::string count = std::to_string(g.samples);
    if (against) Decide(RV::Outcome::Fail, "sample " + count + " is not nearer the moving hand", false);
    else Decide(RV::Outcome::Pass, "all " + count + " samples are nearer the moving hand", false);
}

void TickSample() {
    void* const lid = g.lid.Get();
    if (!lid) { Invalid("the lid is gone"); return; }
    const Hand& moving = g.hand[kMovingSlot];
    const Hand& still = g.hand[kStillSlot];
    if (!moving.poses || !still.poses) return;
    if (const float turned = E::RotatorAngleDeg(still.first, still.rot); turned > kStillDeg) {
        Invalid("the still hand's door turned " + std::to_string(static_cast<int>(turned)) + " deg by itself");
        return;
    }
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
    const bool against = !(a.moving < a.still);
    if (against || g.samples >= kSamples) JudgeSamples(against);
}

// The leg after a PASS, with no verdict of its own: the moving hand has let go, then the still one.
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
    case Phase::Lid: {
        std::string key;
        if (!polled || !HeardRest("lid ", &key)) return;
        g.lid.Set(coop::interactable_sync::ContainerActor(std::wstring(key.begin(), key.end())));
        if (!g.lid.Raw()) { Invalid("the aimed lid is not in the host's world"); return; }
        UE_LOGI("[TWO-HANDS] host judges lid key='%s'", key.c_str());
        g.phase = Phase::Aimed;
        return;
    }
    case Phase::Aimed:
        if (!polled || !Heard("aimed")) return;
        UE_LOGI("[TWO-HANDS] host says go: both hands are aimed");
        Say("go");
        g.phase = Phase::Swing;
        return;
    case Phase::Swing:
        if (!polled || !Heard("held") || !Heard("swung")) return;
        g.mark = g.hand[kMovingSlot].poses;
        g.phase = Phase::Gather;
        return;
    case Phase::Gather:
        if (g.hand[kMovingSlot].poses >= g.mark + kMorePoses) g.phase = Phase::Sample;
        return;
    case Phase::Sample:   // HostAfterDrives: the sample follows this tick's drive writes
    case Phase::MovingOff:
    case Phase::StillOff:
    case Phase::Done:
        return;
    }
}

void HostAfterDrives() {
    if (g.phase == Phase::Sample) TickSample();
}

void HostReset() {
    // The last guest leaving ends the session before HostTick can say it, so a run still judged says it here.
    if ((g.joined[kMovingSlot] || g.joined[kStillSlot]) && g.phase < Phase::MovingOff)
        RV::Say(kTag, RV::Outcome::Invalid, "the session ended before the verdict");
    g = State{};
}

void HostNotePose(int slot, const ue_wrap::FRotator& rot, void* actor) {
    if ((slot != kMovingSlot && slot != kStillSlot) || !actor || actor != g.lid.Raw()) return;
    Hand& hand = g.hand[slot];
    if (g.phase == Phase::Sample && hand.poses) hand.maxStep = std::max(hand.maxStep, E::RotatorAngleDeg(hand.rot, rot));
    if (!hand.poses) hand.first = rot;
    hand.rot = rot;
    ++hand.poses;
}

}  // namespace coop::dev::two_hands_drill::detail

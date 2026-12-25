// coop/dev/setdown_drill_held.cpp -- the host's half of the set-down drill's held case (ini setdown_held); see
// coop/dev/setdown_drill.h.
//
// The client keeps the prop still in its hand. Once the host's copy has lain still under that hand, one plain location
// write moves the copy up, and the drive has to put it back: the game moves a copy so by itself (the base computer's reset),
// while the hand's poses say nothing new. The write gate's bound is above the stillness asked here, so a PASS is the copy
// read back and not a pose of a trembling hand.

#include "setdown_drill_detail.h"

#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_ground.h"
#include "coop/props/remote_prop.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"

#include <windows.h>

namespace coop::dev::setdown_drill::detail::held {
namespace {

namespace E  = ue_wrap::engine;
namespace DC = coop::dev::drill_chat;
namespace DG = coop::dev::drill_ground;
using ue_wrap::FRotator;
using ue_wrap::FVector;

constexpr int   kStillTicks = 60;      // the copy lies still under the hand this many host ticks in a row,
constexpr float kStillCm    = 0.04f;   // within these of the first of them
constexpr float kStillDeg   = 0.08f;
constexpr float kMoveCm     = 100.f;   // the write, straight up
constexpr float kBackCm     = 1.f;     // back in the hand: within these of where the copy lay still
constexpr float kBackDeg    = 1.f;
constexpr int   kBackTicks  = 60;      // the host ticks it has for that

enum class Step { WaitLine, WaitStill, Watch };

Step g_step = Step::WaitLine;
uint64_t g_stepMs = 0;   // 0 until the step's first tick
int g_ticks = 0;         // still ticks in a row, then the ticks since the write
FVector g_at{};          // the copy's pose under the still hand
FRotator g_turn{};

void Next(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
    g_ticks = 0;
}
bool Expired(uint64_t boundMs) { return ::GetTickCount64() - g_stepMs > boundMs; }

// Counts the still ticks; at the last of them, the write.
void StepWaitStill(void* prop, int slot) {
    Wait('H', "the host's copy to lie still under the guest's hand");
    if (Expired(kBindBoundMs)) {
        Invalid('H', "the hand never held still");
        return;
    }
    FVector at{};
    FRotator turn{};
    if (!coop::remote_prop::IsDrivenBy(prop, slot) || !E::TryGetRootPoseRaw(prop, at, turn)) {
        g_ticks = 0;
        return;
    }
    if (!g_ticks || DG::Dist(at, g_at) > kStillCm || E::RotatorAngleDeg(turn, g_turn) > kStillDeg) {
        g_at = at;
        g_turn = turn;
        g_ticks = 1;
        return;
    }
    if (++g_ticks < kStillTicks) return;
    const FVector up{g_at.X, g_at.Y, g_at.Z + kMoveCm};
    FVector got{};
    FRotator gotTurn{};
    if (!E::SetActorLocation(prop, up) || !E::TryGetRootPoseRaw(prop, got, gotTurn) || DG::Dist(got, up) > kBackCm) {
        Invalid('H', "the copy did not take the write");
        return;
    }
    UE_LOGI("[SETDOWN-DRILL] [H] held: the copy lay still %d ticks under slot %d's hand at (%.1f, %.1f, %.1f); written %.0f cm "
            "up", kStillTicks, slot, g_at.X, g_at.Y, g_at.Z, kMoveCm);
    Next(Step::Watch);
}

// The ticks after the write. True once the verdict is said.
bool StepWatch(void* prop, int slot) {
    if (!coop::remote_prop::IsDrivenBy(prop, slot)) {
        Invalid('H', "the hand let the copy go after the write");
        return false;
    }
    FVector at{};
    FRotator turn{};
    if (!E::TryGetRootPoseRaw(prop, at, turn)) {
        Invalid('H', "the copy could not be read after the write");
        return false;
    }
    ++g_ticks;
    const float cm = DG::Dist(at, g_at), deg = E::RotatorAngleDeg(turn, g_turn);
    const bool back = cm <= kBackCm && deg <= kBackDeg;
    if (!back && g_ticks < kBackTicks) return false;
    UE_LOGI("[SETDOWN-DRILL] [H] held: %.1f cm %.2f deg from the hand's pose %d ticks after the write", cm, deg, g_ticks);
    if (back)
        coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Pass, "back after %d ticks", g_ticks);
    else
        coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Fail, "the copy stays %.0f cm from the guest's hand", cm);
    UE_LOGI("[SETDOWN-DRILL] [H] DONE");
    return true;
}

}  // namespace

bool Tick(void* prop, int slot) {
    if (!prop) {
        Invalid('H', "the prop died in the held case");
        return false;
    }
    if (!g_stepMs) g_stepMs = ::GetTickCount64();
    switch (g_step) {
    case Step::WaitLine:
        if (DC::SeenHas(HeldLine())) {
            Next(Step::WaitStill);
            return false;
        }
        Wait('H', "the client's held line");
        if (Expired(kStepBoundMs)) Invalid('H', "the client's held line never came");
        return false;
    case Step::WaitStill: StepWaitStill(prop, slot); return false;
    case Step::Watch: return StepWatch(prop, slot);
    }
    return false;
}

void Reset() {
    g_step = Step::WaitLine;
    g_stepMs = 0;
    g_ticks = 0;
    g_at = {};
    g_turn = {};
}

}  // namespace coop::dev::setdown_drill::detail::held

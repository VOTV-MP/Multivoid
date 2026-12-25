// coop/dev/pc_parts_drill_pairs.cpp -- the pairs arm: a host alone switches the case and the ZIP slot that stands on it on
// again, a few ticks apart; the slot must stay on the case and weigh on it; see coop/dev/pc_parts_drill.h.

#include "pc_parts_drill_detail.h"

#include "ue_wrap/actors/prop.h"  // GetStaticMesh
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/devices/floppy_slot.h"  // SlotOverlapEntries
#include "ue_wrap/devices/laptop.h"
#include "ue_wrap/engine/body_contacts.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"  // GetActorRootPhysicsVelocity
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_physics.h"

#include <windows.h>

#include <cmath>
#include <cstring>
#include <vector>

namespace coop::dev::pc_parts_drill::detail::pairs {
namespace {

namespace E  = ue_wrap::engine;
namespace GT = ue_wrap::game_thread;
namespace L  = ue_wrap::laptop;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;

constexpr int   kGaps = 4;          // the second body comes on 0 to 3 ticks after the first
constexpr int   kRounds = 3;
constexpr int   kTrials = kGaps * 2 * kRounds;  // each round: the case first, then the slot first
constexpr int   kOffTicks = 10;     // both off and in their places before the first comes on
constexpr int   kWatchTicks = 60;   // the slot's fall shows within a few ticks of the second
constexpr float kFellCm = 1.f;
// Both weightless, the case is sent up under the slot: it gives the slot a part of its speed. A case whose pair with the slot
// takes it for unmovable gives none.
constexpr float kPushCmS = 100.f;
constexpr int   kPushTicks = 5;
constexpr float kLossSlack = 0.1f;    // a late pair's loss is that of the pair born with both on, within this part of it
constexpr float kLeastLossCmS = 2.f;  // the pair born with both on takes at least this from the case, or it says nothing
constexpr int   kRenewals = 8;      // of the mouse in the trigger

enum class Phase : uint8_t { Rest, Off, On, Watch, Push, Trigger };

Phase    g_phase = Phase::Rest;
uint64_t g_since = 0;
int      g_tick = 0;
int      g_trial = 0;
float    g_low = 0.f;  // this trial: the slot's lowest height over its place
Rest     g_rest;

struct Result {
    float fell = 0.f;  // cm
    float loss = 0.f;  // cm/s the case gave to the slot
};
Result g_results[kTrials];

struct Home {
    ue_wrap::FVector  at{};
    ue_wrap::FRotator rot{};
};
Home g_home[kParts];

// The ZIP hitbox of the base computer: how often its begin-overlap event ran.
void* g_computer = nullptr;
int   g_begins = 0;
void OnBegin(void* self, void*, void*) {
    if (self && self == g_computer) ++g_begins;
}

void Enter(Phase p) {
    g_phase = p;
    g_tick = 0;
}

int First() { return (g_trial / kGaps) % 2 == 0 ? kCase : kZip; }
int Second() { return First() == kCase ? kZip : kCase; }
int Gap() { return g_trial % kGaps; }

void* MeshOf(int part) {
    Part p;
    return ReadPart(part, p) ? ue_wrap::prop::GetStaticMesh(p.actor) : nullptr;
}

bool SetWeight(bool on) {
    return E::SetComponentEnableGravity(MeshOf(kCase), on) && E::SetComponentEnableGravity(MeshOf(kZip), on);
}

// The body off and in its place.
bool PlaceOff(int part) {
    Part p;
    if (!ReadPart(part, p)) return false;
    return E::SetComponentSimulatePhysics(ue_wrap::prop::GetStaticMesh(p.actor), false) &&
           E::SetActorLocation(p.actor, g_home[part].at) && E::SetActorRotation(p.actor, g_home[part].rot);
}

// Every byte of the body's settings after a renewal against before it, the body off as at every renewal of the mod's.
bool SettingsKept(int part) {
    if (!PlaceOff(part)) {
        Finish(RV::Outcome::Invalid, "%ls was not put back", L::PartComponent(part));
        return false;
    }
    void* const mesh = MeshOf(part);
    void* const cls = R::FindClass(ue_wrap::profile::name::PrimitiveComponentClass);
    void* const body = cls ? R::PropertyInnerStruct(cls, L"BodyInstance") : nullptr;
    const int32_t at = cls ? R::FindPropertyOffset(cls, L"BodyInstance") : -1;
    const int32_t size = body ? R::StructSize(body) : 0;
    if (!mesh || at < 0 || size <= 0) {
        Finish(RV::Outcome::Invalid, "the body of %ls does not read", L::PartComponent(part));
        return false;
    }
    const auto* const now = static_cast<const uint8_t*>(mesh) + at;
    const std::vector<uint8_t> before(now, now + size);
    if (!E::RenewContactPairs(mesh)) {
        Finish(RV::Outcome::Invalid, "the contact pairs of %ls were not renewed", L::PartComponent(part));
        return false;
    }
    for (int32_t i = 0; i < size; ++i) {
        if (before[i] == now[i]) continue;
        Finish(RV::Outcome::Fail, "a renewal changed the body of %ls: byte %d of %d was %02x, is %02x", L::PartComponent(part), i,
               size, before[i], now[i]);
        return false;
    }
    UE_LOGI("pc-parts-drill: PAIRS the body of %ls kept its %d bytes through a renewal", L::PartComponent(part), size);
    return true;
}

void TickRest() {
    if (!g_rest.Tick()) {
        if (g_since == 0) g_since = ::GetTickCount64();
        else if (::GetTickCount64() - g_since > BoundMs())
            Finish(RV::Outcome::Invalid, "the rest of the five in the host's world did not come");
        return;
    }
    for (const int i : {kCase, kZip, kMouse}) {
        Part p;
        if (!ReadPart(i, p) || !E::TryGetActorRotation(p.actor, g_home[i].rot))
            return Finish(RV::Outcome::Invalid, "%ls does not read", L::PartComponent(i));
        g_home[i].at = p.at;
    }
    SayMeasure("host");
    if (PairsRed()) E::SetContactRenewalsOff(true);
    Enter(Phase::Off);
}

// The trials are over: the settings, then the mouse into the hitbox the computer takes a disk by.
void AfterTrials() {
    if (!SettingsKept(kCase) || !SettingsKept(kZip)) return;
    g_computer = L::Instance();
    ue_wrap::facts::Resolved entries[ue_wrap::floppy_slot::kMaxSlotOverlapEntries];
    const auto kind = ue_wrap::floppy_slot::DeviceKind::Laptop;
    const size_t n = ue_wrap::floppy_slot::SlotOverlapEntries(kind, entries, ue_wrap::floppy_slot::kMaxSlotOverlapEntries);
    const int32_t off = g_computer ? R::FindPropertyOffset(R::ClassOf(g_computer), L"zipHitbox") : -1;
    void* const box = off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const char*>(g_computer) + off) : nullptr;
    ue_wrap::FVector at{};
    Part mouse;
    if (n == 0 || !box || !E::TryGetComponentLocation(box, at) || !ReadPart(kMouse, mouse) || !PlaceOff(kMouse))
        return Finish(RV::Outcome::Invalid, "the computer's ZIP hitbox or the mouse does not read (%zu entries)", n);
    for (size_t i = 0; i < n; ++i)
        if (!GT::RegisterPostObserver(entries[i], &OnBegin))
            return Finish(RV::Outcome::Invalid, "the hitbox's event could not be watched");
    E::SetActorLocation(mouse.actor, at);
    Enter(Phase::Trigger);
}

void TickTrigger() {
    static int s_placed = 0;
    ++g_tick;
    if (g_tick < kOffTicks) return;
    if (g_tick == kOffTicks) {
        s_placed = g_begins;
        if (s_placed == 0) return Finish(RV::Outcome::Invalid, "the hitbox did not see the mouse put into it");
        void* const mesh = MeshOf(kMouse);
        for (int i = 0; i < kRenewals; ++i)
            if (!E::RenewContactPairs(mesh)) return Finish(RV::Outcome::Invalid, "the mouse's contact pairs were not renewed");
        return;
    }
    if (g_tick < kOffTicks * 2) return;
    const int more = g_begins - s_placed;  // before the mouse goes home, which may begin an overlap of its own
    PlaceOff(kMouse);
    E::SetComponentSimulatePhysics(MeshOf(kMouse), true);
    if (more) return Finish(RV::Outcome::Fail, "%d renewals ran the hitbox's begin event %d more times", kRenewals, more);
    Finish(RV::Outcome::Pass, "the slot stayed on the case and weighed on it in %d trials, a renewal changed no setting and "
           "ran no overlap event", kTrials);
}

// All the trials are read before the verdict: they are one measurement of a few seconds, and each order shows the fault in its
// own way.
void JudgeTrials() {
    int fell = 0, stiff = 0, untold = 0;
    float deepest = 0.f;
    for (int i = 0; i < kTrials; ++i) {
        const Result& r = g_results[i];
        const float whole = g_results[i - i % kGaps].loss;  // the same order with both on in one tick
        if (r.fell >= kFellCm) {
            ++fell;
            deepest = std::fmax(deepest, r.fell);
        } else if (whole < kLeastLossCmS) {
            ++untold;
        } else if (std::fabs(r.loss - whole) > whole * kLossSlack) {
            ++stiff;
        }
    }
    if (fell || stiff)
        return Finish(RV::Outcome::Fail, "the slot fell through the case in %d of %d trials (%.1f cm at most) and did not weigh on "
                      "it as it should in %d", fell, kTrials, deepest, stiff);
    if (untold)
        return Finish(RV::Outcome::Invalid, "with both on in one tick the case gave the slot too little speed to judge %d "
                      "trials by", untold);
    AfterTrials();
}

void EndTrial() {
    const Result& r = g_results[g_trial];
    UE_LOGI("pc-parts-drill: PAIRS trial %d (%ls first, the other %d ticks later): the slot fell %.2f cm, the case gave it "
            "%.2f cm/s", g_trial + 1, L::PartComponent(First()), Gap(), r.fell, r.loss);
    if (++g_trial < kTrials) return Enter(Phase::Off);
    JudgeTrials();
}

void TickPush() {
    if (g_tick == 0 && (!SetWeight(false) || !E::SetComponentLinearVelocity(MeshOf(kZip), 0.f, 0.f, 0.f) ||
                        !E::SetComponentLinearVelocity(MeshOf(kCase), 0.f, 0.f, kPushCmS)))
        return Finish(RV::Outcome::Invalid, "the case was not sent up");
    if (g_tick++ < kPushTicks) return;
    Part box;
    ue_wrap::FVector lin{}, ang{};
    if (!ReadPart(kCase, box) || !E::GetActorRootPhysicsVelocity(box.actor, lin, ang) || !SetWeight(true))
        return Finish(RV::Outcome::Invalid, "the case's speed does not read");
    g_results[g_trial].loss = kPushCmS - lin.Z;
    EndTrial();
}

void TickWatch() {
    Part slot;
    if (!ReadPart(kZip, slot)) return Finish(RV::Outcome::Invalid, "the ZIP slot does not read");
    const float over = slot.at.Z - g_home[kZip].at.Z;
    if (over < g_low) g_low = over;
    if (++g_tick < kWatchTicks && g_low > -kFellCm) return;
    g_results[g_trial].fell = -g_low;
    if (g_low <= -kFellCm) return EndTrial();
    Enter(Phase::Push);
}

}  // namespace

void Tick() {
    switch (g_phase) {
    case Phase::Rest:
        return TickRest();
    case Phase::Off:
        if (g_tick == 0 && (!PlaceOff(kCase) || !PlaceOff(kZip)))
            return Finish(RV::Outcome::Invalid, "the case and the slot were not put back");
        if (++g_tick < kOffTicks) return;
        g_low = 0.f;
        return Enter(Phase::On);
    case Phase::On:
        if (g_tick == 0 && !E::SetComponentSimulatePhysics(MeshOf(First()), true))
            return Finish(RV::Outcome::Invalid, "the first body was not switched on");
        if (g_tick++ < Gap()) return;
        if (!E::SetComponentSimulatePhysics(MeshOf(Second()), true))
            return Finish(RV::Outcome::Invalid, "the second body was not switched on");
        return Enter(Phase::Watch);
    case Phase::Watch:
        return TickWatch();
    case Phase::Push:
        return TickPush();
    case Phase::Trigger:
        return TickTrigger();
    }
}

}  // namespace coop::dev::pc_parts_drill::detail::pairs

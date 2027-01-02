// coop/dev/hole_drill_arms.cpp -- the Hole drill's arms `hide` and `two`; see coop/dev/hole_drill.h.
//
// A FAIL is decided on what a peer counted or judged. A bound only says INVALID.

#include "hole_drill_detail.h"

#include "coop/dev/hole_red.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/firm_ground.h"
#include "coop/player/hit_judge.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_hide.h"
#include "coop/player/remote_player.h"
#include "coop/session/teleport_client.h"
#include "coop/world/hole_sync.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_pawn.h"  // DestroyActor

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>

namespace coop::dev::hole_drill::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace FG = coop::firm_ground;
namespace HS = coop::hole_sync;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
using ue_wrap::FVector;

constexpr int kGuards = 128;
constexpr float kRingsCm[] = {600.f, 1000.f, 1500.f, 2000.f, 2500.f, 3000.f, 3500.f, 4000.f};
constexpr int kPerRing = 24;
constexpr int kPlaces = static_cast<int>(std::size(kRingsCm)) * kPerRing;
constexpr int kPlacesPerTick = 4;
constexpr float kHideTopCm = 1000.f;     // a place is asked from this far over slot 1, kClaimStepCm at a time, down to
constexpr int kHideHeights = 9;          // as far under it
constexpr float kNearGuardCm = 6000.f;   // past a guard's own sight, 5000
constexpr float kHeadCm = 60.f;          // a body's head over its middle, as hole_sync's sight has it
constexpr float kThereCm = 300.f;        // how near its stand a body stands there
// A guard keeps a target whose sense finds nothing for 10 s (its own retriggerable delay) and senses every half second:
// three times that, for the one guard left.
constexpr uint32_t kKeepSenses = 60;
constexpr float kStandLiftCm = 100.f;    // a claim this far over the bottom room's own place
constexpr float kBesideCm = 200.f;
constexpr float kRoundCm = 7000.f;       // two: the guests stand this far from the device
constexpr float kClaimTopCm = 1500.f;
constexpr float kClaimStepCm = 250.f;    // the heights a stand is asked at, from 15 m over the device to 15 m under it
constexpr int kClaimSteps = 12;
constexpr float kSenseCm = 5000.f, kBehind = -0.25f;  // a guard's sense, its range and angle, as hole_sync's sight has it
constexpr float kRedOffCm = 1000.f;      // [dev] red `stand`

ue_wrap::CachedObjRef g_holder, g_body;  // hide: the guard that took slot 1, and the body it took
uint64_t g_standsHeardMs = 0;            // a guest, two: when the host's nine words were all here
FVector g_around{};     // hide: where slot 1 stood when a guard took it
FVector g_hide{};       // hide: the stand behind the walls
int g_tried = 0, g_firm = 0, g_reached = 0;
uint32_t g_sensesAt = 0;
bool g_hunted[3] = {};  // two: a guard had this slot as its target
FVector g_stands[3]{};  // two: where each of the three was sent, by slot

float Dist(const FVector& a, const FVector& b) { return std::hypot(a.X - b.X, a.Y - b.Y, a.Z - b.Z); }

coop::RemotePlayer* PlayerAt(int slot) { return coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot)); }

void* BodyOf(int slot) {
    coop::RemotePlayer* const p = PlayerAt(slot);
    return p && p->valid() ? p->GetActor() : nullptr;
}

bool LocationOf(int slot, FVector& at) {
    coop::RemotePlayer* const p = PlayerAt(slot);
    return p && p->valid() && p->HasPose() && p->TryGetLocation(at);
}

bool StandsAt(int slot, const FVector& stand) {
    FVector at{};
    return LocationOf(slot, at) && Dist(at, stand) <= kThereCm;
}

// The first guard that has `body` as its target, or null.
void* HolderOf(void* body) {
    if (!body) return nullptr;
    void* guards[kGuards];
    const int n = Live(L"kavotia_C", guards, kGuards);
    void** const found = std::find_if(guards, guards + n, [body](void* g) { return Field(g, L"lookingAt") == body; });
    return found == guards + n ? nullptr : *found;
}

// `holder` is left the only guard, since thirty round the Hole leave no place none of them sees, and its walking is stopped by
// the engine's DisableMovement: a walking guard runs at the one it holds and finds the hide. False when either could not be.
bool LeaveOnly(void* holder) {
    void* guards[kGuards];
    const int n = Live(L"kavotia_C", guards, kGuards);
    for (int i = 0; i < n; ++i)
        if (guards[i] != holder && !E::DestroyActor(guards[i])) return false;
    void* const cmc = E::GetCharacterMovementComponent(holder);
    void* const fn = cmc ? R::FindDispatchFunctionCached(R::ClassOf(cmc), L"DisableMovement") : nullptr;
    ue_wrap::ParamFrame f(fn);
    return f.valid() && ue_wrap::Call(cmc, f);
}

// The highest stand the host's world gives slot 1 at `claim`'s place, from kHideTopCm over it down.
bool StandNear(FVector claim, FVector& stand) {
    claim.Z += kHideTopCm;
    for (int k = 0; k < kHideHeights; ++k, claim.Z -= kClaimStepCm)
        if (FG::FirmGround(1, false, claim, &stand) == FG::Refusal::None) return true;
    return false;
}

// Why the Igetis is not known to be uncalmed, or null. Calmed, it takes every guard's target away itself.
const char* Calmed() {
    static R::BoolOffset s_visited{L"visited"};
    void* const igetis = First(L"igetis_C");
    int32_t off = -1;
    uint8_t mask = 0;
    if (!igetis || !s_visited.Of(igetis, off, mask)) return "the Igetis's `visited` could not be read";
    return (static_cast<const uint8_t*>(igetis)[off] & mask) ? "the Igetis was calmed" : nullptr;
}

// Whether a guard at `guard`, turned by `yawDeg`, would sense a body at `at` with no wall between.
bool SensedButForWall(const FVector& at, const FVector& guard, float yawDeg) {
    const float yaw = yawDeg * 0.0174532925f, dist = Dist(at, guard);
    const float ahead = (at.X - guard.X) * std::cos(yaw) + (at.Y - guard.Y) * std::sin(yaw);
    return dist < kSenseCm && ahead > kBehind * dist;
}

// The two lines from a guard's head to a body at `at`, to its middle and to its head, as the host's sight of a guest asks
// them. A line that was not read counts as neither.
struct Lines {
    bool blocked = false;  // both
    bool clear = false;    // either
};
Lines LinesFrom(void* guard, const FVector& at) {
    FVector eye{};
    void* const head = Field(guard, L"head");
    if (!head || !E::TryGetComponentLocation(head, eye)) return {};
    const int middle = ue_wrap::trace::LineBlockedStatDyn(guard, eye, at);
    const int top = ue_wrap::trace::LineBlockedStatDyn(guard, eye, {at.X, at.Y, at.Z + kHeadCm});
    return {middle == 1 && top == 1, middle == 0 || top == 0};
}

// Every guard near a body at `at` has both lines blocked.
bool WalledOff(const FVector& at) {
    void* guards[kGuards];
    const int n = Live(L"kavotia_C", guards, kGuards);
    for (int i = 0; i < n; ++i) {
        FVector guard{};
        if (!E::TryGetActorLocation(guards[i], guard)) return false;
        if (Dist(guard, at) <= kNearGuardCm && !LinesFrom(guards[i], at).blocked) return false;
    }
    return true;
}

// A guard near a body at `at` has a clear line to it.
bool InSight(const FVector& at) {
    void* guards[kGuards];
    const int n = Live(L"kavotia_C", guards, kGuards);
    return std::any_of(guards, guards + n, [&at](void* g) {
        FVector guard{};
        return E::TryGetActorLocation(g, guard) && Dist(guard, at) <= kNearGuardCm && LinesFrom(g, at).clear;
    });
}

// The first place on the rings round slot 1 that the host's world gives a stand on, that the guard holding slot 1 would
// sense but for a wall, and that no near guard has a line to.
void ChooseHide(coop::net::Session& s) {
    void* const holder = g_holder.Get();
    FVector guard{};
    ue_wrap::FRotator facing{};
    if (!holder || !E::TryGetActorLocation(holder, guard) || !E::TryGetActorRotation(holder, facing))
        return End(RV::Outcome::Invalid, "the guard that took slot 1 could not be read as the hide was chosen");
    for (int k = 0; k < kPlacesPerTick && g_tried < kPlaces; ++k) {
        const float radius = kRingsCm[g_tried / kPerRing];
        const float turn = static_cast<float>(g_tried % kPerRing) * 6.2831853f / kPerRing;
        ++g_tried;
        const FVector claim{g_around.X + radius * std::cos(turn), g_around.Y + radius * std::sin(turn), g_around.Z};
        FVector stand{};
        if (!StandNear(claim, stand)) continue;
        ++g_firm;
        if (!SensedButForWall(stand, guard, facing.Yaw)) continue;
        ++g_reached;
        if (!WalledOff(stand)) continue;
        if (!coop::teleport_client::OrderToPose(s, 1, stand, {}))
            return End(RV::Outcome::Invalid, "slot 1 could not be sent to the hide");
        g_hide = stand;
        UE_LOGI("[HOLE-DRILL] [H] the hide is (%.0f, %.0f, %.0f), %.0f cm from slot 1, place %d", stand.X, stand.Y, stand.Z,
                Dist(stand, g_around), g_tried);
        return Go(kHideStep + 2);
    }
    if (g_tried >= kPlaces)
        End(RV::Outcome::Invalid, "no hide among %d places tried, %d of them firm ground, %d of those in the guard's sense",
            g_tried, g_firm, g_reached);
}

void HideTick(coop::net::Session& s) {
    const char* why = nullptr;
    FVector at{};
    switch (g_step - kHideStep) {
    case 0: {
        void* const body = BodyOf(1);
        void* const holder = HolderOf(body);
        if (!holder || !LocationOf(1, g_around)) return Wait("no guard took slot 1 as its target");
        if (!LeaveOnly(holder)) return End(RV::Outcome::Invalid, "the guard could not be left alone or its walking stopped");
        g_holder.Set(holder);
        g_body.Set(body);
        return Go(kHideStep + 1);
    }
    case 1:
        return ChooseHide(s);
    case 2:
        if (!coop::hit_judge::SlotAlive(1, why))
            return End(RV::Outcome::Invalid, "slot 1 was not alive on its way to the hide (%s)", why);
        if (!StandsAt(1, g_hide)) return Wait("slot 1 did not come to the hide");
        g_sensesAt = HS::Seen().senses;
        return Go(kHideStep + 3);
    default: {
        if (!coop::hit_judge::SlotAlive(1, why))
            return End(RV::Outcome::Invalid, "slot 1 was not alive behind the wall (%s)", why);
        if (!LocationOf(1, at)) return Wait("slot 1's body could not be read");
        void* const body = BodyOf(1);
        if (!g_body.Is(body)) return End(RV::Outcome::Invalid, "slot 1's body was replaced behind the wall");
        void* const holder = g_holder.Get();
        FVector guard{};
        if (!holder || !E::TryGetActorLocation(holder, guard))
            return End(RV::Outcome::Invalid, "the guard that took slot 1 is gone");
        if (InSight(at)) return End(RV::Outcome::Invalid, "a guard has a line to slot 1 in the hide");
        if (const char* const calm = Calmed()) return End(RV::Outcome::Invalid, "%s", calm);
        if (Dist(at, guard) >= kSenseCm)
            return End(RV::Outcome::Invalid, "slot 1 is out of the range of the guard that took it");
        const uint32_t senses = HS::Seen().senses - g_sensesAt;
        if (!HolderOf(body)) {
            void* guards[kGuards];
            const int live = Live(L"kavotia_C", guards, kGuards);
            if (senses < static_cast<uint32_t>(live))
                return End(RV::Outcome::Invalid, "slot 1 was let go after %u senses, fewer than one for each of the %d guards",
                           senses, live);
            return End(RV::Outcome::Pass, "no guard hunts slot 1 behind the wall, %u senses after it came there", senses);
        }
        if (senses >= kKeepSenses)
            return End(RV::Outcome::Fail, "a guard still hunts slot 1 after %u senses with a wall between", senses);
        return Wait("the guards stopped sensing");
    }
    }
}

bool HeardFrom(uint32_t word, uint32_t slot) {
    const auto all = Heard(word);
    return std::any_of(all.begin(), all.end(), [slot](uint32_t v) { return (v >> kSlotShift) == slot; });
}
bool HeardFromBoth(uint32_t word) { return HeardFrom(word, 1) && HeardFrom(word, 2); }

// Both guests are hunted and struck, each by what the host counted of its own.
void HuntBoth() {
    const HS::Counts& n = HS::Seen();
    for (int slot = 1; slot <= 2; ++slot) g_hunted[slot] = g_hunted[slot] || HolderOf(BodyOf(slot));
    if (n.sighted >= kSighted && n.handed == 0)
        return End(RV::Outcome::Fail, "a guard saw a guest %u times and was never handed it", n.sighted);
    if (n.inReach >= kInReach && n.sighted == 0)
        return End(RV::Outcome::Fail, "the guards had a guest in their range %u times and never saw it", n.inReach);
    if (n.shots >= kShots && g_hunted[1] && g_hunted[2] && (!n.deliveredTo[1] || !n.deliveredTo[2]))
        return End(RV::Outcome::Fail, "of the guards' %u shots %u crossed slot 1's body and %u slot 2's: they do not aim at both",
                   n.shots, n.deliveredTo[1], n.deliveredTo[2]);
    if (!g_hunted[1] || !g_hunted[2] || !n.deliveredTo[1] || !n.deliveredTo[2])
        return Wait("the two guests were not each hunted and struck");
    Say(kStruck, n.delivered);
    Go(kTwoStep + 2);
}

// The three are sent to the bottom room: the host to a stand by its place, each guest to one beside the host.
void SendBelow(coop::net::Session& s, void* me) {
    FVector room{};
    if (!PlaceOf(L"holeBottom_C", room)) return End(RV::Outcome::Invalid, "no bottom room stands");
    const FVector claim{room.X, room.Y, room.Z + kStandLiftCm};
    FG::Refusal said = FG::FirmGround(-1, false, claim, &g_stands[0]);
    if (said != FG::Refusal::None)
        return End(RV::Outcome::Invalid, "the bottom room gives the host no stand: %s at (%.0f, %.0f, %.0f)", FG::Why(said),
                   claim.X, claim.Y, claim.Z);
    for (int slot = 1; slot <= 2; ++slot) {
        const FVector beside{g_stands[0].X + (slot == 1 ? kBesideCm : 0.f), g_stands[0].Y + (slot == 2 ? kBesideCm : 0.f),
                             g_stands[0].Z};
        said = FG::FirmGround(slot, false, beside, &g_stands[slot]);
        if (said != FG::Refusal::None)
            return End(RV::Outcome::Invalid, "the bottom room gives slot %d no stand: %s at (%.0f, %.0f, %.0f)", slot,
                       FG::Why(said), beside.X, beside.Y, beside.Z);
    }
    if (!MoveHost(me, g_stands[0])) return End(RV::Outcome::Invalid, "the host could not go to the bottom room");
    for (int slot = 1; slot <= 2; ++slot)
        if (!coop::teleport_client::OrderToPose(s, slot, g_stands[slot], {}))
            return End(RV::Outcome::Invalid, "slot %d could not be sent to the bottom room", slot);
    Go(kTwoStep + 4);
}

// A stand for `slot` kRoundCm from the device: slot 1 on its +X side, slot 2 at the first other side that has ground, the
// farthest from slot 1 first. The ground may lie under or over the device's height, and a claim is asked a short way down.
bool StandRound(int slot, const FVector& device, FVector& stand) {
    constexpr float kOne[] = {0.f}, kTwo[] = {180.f, 90.f, -90.f, 135.f, -135.f, 60.f, -60.f, 45.f, -45.f, 30.f, -30.f};
    const float* const first = slot == 1 ? std::begin(kOne) : std::begin(kTwo);
    const float* const last = slot == 1 ? std::end(kOne) : std::end(kTwo);
    for (const float* deg = first; deg != last; ++deg) {
        const float rad = *deg * 0.0174533f;
        FVector claim{device.X + kRoundCm * std::cos(rad), device.Y + kRoundCm * std::sin(rad), device.Z + kClaimTopCm};
        for (int step = 0; step <= kClaimSteps; ++step, claim.Z -= kClaimStepCm) {
            if (FG::FirmGround(slot, false, claim, &stand) != FG::Refusal::None) continue;
            UE_LOGI("[HOLE-DRILL] [H] slot %d stands at (%.0f, %.0f, %.0f), %.0f degrees round the device", slot, stand.X,
                    stand.Y, stand.Z, *deg);
            return true;
        }
    }
    return false;
}

uint32_t Packed(float cm) { return static_cast<uint32_t>(static_cast<int32_t>(std::lround(cm)) + kStandZero); }

void TwoTick(coop::net::Session& s, void* me) {
    const char* why = nullptr;
    FVector at{};
    switch (g_step - kTwoStep) {
    case 0: {
        if (!HeardFromBoth(kSame)) return Wait("a guest said nothing of its parts");
        if (!PlaceOf(L"holeDevice_C", at)) return End(RV::Outcome::Invalid, "no device stands");
        for (int slot = 1; slot <= 2; ++slot) {
            FVector stand{};
            if (!StandRound(slot, at, stand))
                return End(RV::Outcome::Invalid, "the Hole gives slot %d no stand %.0f cm from the device at (%.0f, %.0f, %.0f)",
                           slot, kRoundCm, at.X, at.Y, at.Z);
            if (!coop::teleport_client::OrderToPose(s, slot, stand, {}))
                return End(RV::Outcome::Invalid, "slot %d could not be sent to the Hole", slot);
        }
        return Go(kTwoStep + 1);
    }
    case 1:
        return HuntBoth();
    case 2:
        if (!HeardFromBoth(kHurt)) return Wait("a guest said nothing of its hit");
        return Go(kTwoStep + 3);
    case 3:   // one that died is revived by the game before it is sent anywhere
        if (!coop::hit_judge::SlotAlive(1, why) || !coop::hit_judge::SlotAlive(2, why))
            return Wait("a guest did not revive");
        return SendBelow(s, me);
    case 4:
        if (!StandsAt(1, g_stands[1]) || !StandsAt(2, g_stands[2])) return Wait("a guest did not come to the bottom room");
        for (int slot = 0; slot < 3; ++slot) {
            // [dev] the drill's red: the host's own stand is told 10 m off, so no guest finds it there.
            const float off = slot == 0 && coop::dev::hole_red::Is("stand") ? kRedOffCm : 0.f;
            Say(kStandAt, Packed(g_stands[slot].X + off));
            Say(kStandAt, Packed(g_stands[slot].Y));
            Say(kStandAt, Packed(g_stands[slot].Z));
        }
        return Go(kTwoStep + 5);
    default: {
        const bool there = StandsAt(1, g_stands[1]) && StandsAt(2, g_stands[2]);
        for (int slot = 1; there && slot <= 2; ++slot)
            if (coop::puppet_hide::Hidden(static_cast<uint8_t>(slot)))
                return End(RV::Outcome::Fail, "the host has both guests in the bottom room and hides slot %d's body", slot);
        if (there && HeardFromBoth(kSees))
            return End(RV::Outcome::Pass,
                       "slots 1 and 2 were hunted and struck (%u and %u shots) and hurt by the host's hits alone; the three "
                       "in the bottom room each see the other two",
                       HS::Seen().deliveredTo[1], HS::Seen().deliveredTo[2]);
        return Wait("a peer did not see the two others");
    }
    }
}

// A guest's view of another player at its stand: a body that is valid, has had a pose and is not hidden, as the chat
// circle reads a guest's place (coop/comms/chat_circle, GuestPlace).
bool Shown(int slot, const FVector& stand) {
    return !coop::puppet_hide::Hidden(static_cast<uint8_t>(slot)) && StandsAt(slot, stand);
}

// Whether a pose newer than `sinceMs` shows that `slot` is not seen at `stand`: its body hidden, or the stream's place for
// it off the stand. With no newer pose the stream has not answered.
bool SeenElsewhere(int slot, const FVector& stand, uint64_t sinceMs) {
    coop::RemotePlayer* const p = PlayerAt(slot);
    if (!p || p->LastPoseMs() <= sinceMs) return false;
    if (coop::puppet_hide::Hidden(static_cast<uint8_t>(slot))) return true;
    FVector at{};
    return p->TryGetStreamedLocation(at) && Dist(at, stand) > kThereCm;
}

}  // namespace

void HostArm(coop::net::Session& s, void* me) {
    if (CurrentArm() == Arm::Hide) return HideTick(s);
    TwoTick(s, me);
}

void GuestArm() {
    if (g_step == kGuestStep) {
        const auto words = Heard(kStandAt);
        if (words.size() < 9) return;
        for (int slot = 0; slot < 3; ++slot) {
            const auto cm = [&](int axis) {
                return static_cast<float>(static_cast<int32_t>(words[slot * 3 + axis]) - kStandZero);
            };
            g_stands[slot] = {cm(0), cm(1), cm(2)};
        }
        g_standsHeardMs = coop::net::NowMs();
        return Go(kGuestStep + 1);
    }
    // A player is said not to be seen only on a pose newer than the host's words. While one is neither seen nor so said,
    // this peer says nothing more, and the host's bound ends the run INVALID.
    const int mine = coop::players::Registry::Get().LocalPeerId();
    bool all = true;
    for (int slot = 0; slot < 3; ++slot) {
        if (slot == mine || Shown(slot, g_stands[slot])) continue;
        all = false;
        if (!SeenElsewhere(slot, g_stands[slot], g_standsHeardMs)) continue;
        FVector at{};
        const bool read = PlayerAt(slot)->TryGetStreamedLocation(at);
        UE_LOGW("[HOLE-DRILL] [C] slot %d is not seen at its stand: hidden %d, %.0f cm from it", slot,
                coop::puppet_hide::Hidden(static_cast<uint8_t>(slot)) ? 1 : 0, read ? Dist(at, g_stands[slot]) : -1.f);
        Say(kNot, kNotSeen);
        return Go(99);
    }
    if (!all) return;
    Say(kSees);
    Go(99);
}

}  // namespace coop::dev::hole_drill::detail

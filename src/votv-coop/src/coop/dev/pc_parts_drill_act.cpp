// coop/dev/pc_parts_drill_act.cpp -- one act on a part by this peer's player: the director walks there, the player's own
// grab, fire key and let-go do the rest; see coop/dev/pc_parts_drill.h.

#include "pc_parts_drill_detail.h"

#include "coop/dev/director/aimed_grab.h"
#include "coop/dev/director/director.h"
#include "coop/dev/director/routes.h"
#include "coop/dev/drill_hand.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/laptop.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace coop::dev::pc_parts_drill::detail {
namespace {

namespace D = coop::director;
namespace E = ue_wrap::engine;
namespace L = ue_wrap::laptop;

constexpr float kGrabReachCm = 150.f;  // the use key's trace takes a part from here
constexpr float kRingCm = 200.f;       // the stands about the carrier's own place a part is carried to
constexpr float kClearCm = 150.f;      // and how far from the part's own place such a stand is
constexpr int   kStands = 8;
constexpr float kStandReachCm = 60.f;
constexpr float kSideRingsCm[] = {80.f, 110.f, 150.f};   // the stands about a part that something hides from the first one:
constexpr int   kSideStands = 16;      // a step aside sees past a chair's back, so they lie close together,
constexpr float kSideReachCm = 25.f;   // the walk ends near the stand whose sight was tested,
constexpr float kNewSideCm = 40.f;     // and each is a step or more from the player's place
constexpr size_t kMaxSides = 6;
constexpr int   kWalkDeadlineS = 100;
constexpr int   kCarryDeadlineS = 30;  // a carry to a stand; one that the desk or a chair stops tries the next stand
constexpr float kThrowPitchDeg = -60.f;
constexpr int   kHandTicks = 30;       // the carried part hangs still in the hand this long before it is let go

}  // namespace

Act::Act() = default;
Act::~Act() = default;

void Act::Begin(Kind kind, int part) {
    Reset();
    kind_ = kind;
    part_ = part;
}

void Act::Reset() {
    if (walk_ && walk_->state.load() == 0) D::CancelBackgroundWalk(*walk_);
    walk_.reset();
    grab_.reset();
    sides_.clear();
    side_ = 0;
    carryTo_.clear();
    carry_ = 0;
    sidesAsked_ = false;
    grabMissed_ = false;
    hidden_ = false;
    kind_ = Kind::None;
    phase_ = Phase::Start;
    why_ = "";
}

Act::State Act::Fail(const char* why) {
    why_ = why;
    kind_ = Kind::None;
    return State::Failed;
}

// Another part, the desk, the screen or a peer's player can stand before the part: step round it, as a player would, to a
// stand whose eye sees it.
bool Act::WalkToAnotherSide(void* player, const Part& part) {
    if (!sidesAsked_) {
        sidesAsked_ = true;
        ue_wrap::FVector me{};
        if (!E::TryGetActorLocation(player, me)) return false;
        const ue_wrap::FVector cam = E::GetCameraLocation();
        int blind = 0;
        for (const float ring : kSideRingsCm)
            for (const ue_wrap::FVector& at : D::ReachableStandpoints(player, part.at, ring, kSideStands, kSideReachCm)) {
                if (sides_.size() >= kMaxSides || std::hypot(at.X - me.X, at.Y - me.Y) < kNewSideCm) continue;
                if (D::InSight(player, {at.X + cam.X - me.X, at.Y + cam.Y - me.Y, at.Z + cam.Z - me.Z}, part.actor))
                    sides_.push_back(at);
                else
                    ++blind;
            }
        UE_LOGI("pc-parts-drill: %ls is seen from %zu stand(s) about it and hidden from %d", L::PartComponent(part_),
                sides_.size(), blind);
    }
    if (side_ >= sides_.size()) return false;
    const ue_wrap::FVector to = sides_[side_++];
    UE_LOGI("pc-parts-drill: %ls is hidden from here, going to side %zu of %zu at (%.0f,%.0f)", L::PartComponent(part_),
            side_, sides_.size(), to.X, to.Y);
    grab_.reset();
    walk_ = D::StartBackgroundWalk(to, kSideReachCm, kWalkDeadlineS, /*carry=*/false, part.actor);
    phase_ = Phase::Walk;
    return true;
}

// The part is in the hand: what the act does with it.
Act::State Act::Grabbed(void* player, void* part) {
    if (kind_ == Kind::Hold) {
        kind_ = Kind::None;
        return State::Done;
    }
    // A stand clear of the part's own place, the ones nearest the case first: farther off the part hangs on its cable, creeps
    // on and comes to no rest. A ring about the computer itself led through the next room's doors.
    ue_wrap::FVector me{};
    Part box;
    if (!E::TryGetActorLocation(player, me) || !ReadPart(kCase, box)) return Fail("the player's or the case's place does not read");
    std::string trace;
    const auto stands = D::ReachableStandpoints(player, me, kRingCm, kStands, kStandReachCm, nullptr, &trace);
    for (const ue_wrap::FVector& at : stands)
        if (std::hypot(at.X - from_.X, at.Y - from_.Y) >= kClearCm) carryTo_.push_back(at);
    if (ArmNow() != Arm::Rest || kind_ != Kind::Throw)
        std::stable_sort(carryTo_.begin(), carryTo_.end(), [&box](const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
            return std::hypot(a.X - box.at.X, a.Y - box.at.Y) < std::hypot(b.X - box.at.X, b.Y - box.at.Y);
        });
    if (carryTo_.empty()) {
        UE_LOGW("pc-parts-drill: %zu stand(s) reached from (%.0f,%.0f,%.0f), none clear of the part: %s", stands.size(),
                me.X, me.Y, me.Z, trace.c_str());
        return Fail("no NavMesh route reaches a stand to carry it to");
    }
    CarryOn(part);
    return State::Working;
}

void Act::CarryOn(void* part) {
    walk_ = D::StartBackgroundWalk(carryTo_[carry_++], kStandReachCm, kCarryDeadlineS, /*carry=*/true, part);
    phase_ = Phase::CarryWalk;
}

Act::State Act::Tick() {
    if (kind_ == Kind::None) return State::Idle;
    void* const me = coop::players::Registry::Get().Local();
    Part p;
    if (!me || !ReadPart(part_, p)) return Fail("the player or the part does not read");
    if (phase_ == Phase::Start) {
        from_ = p.at;
        walk_ = D::StartBackgroundWalk(p.at, kGrabReachCm, kWalkDeadlineS, /*carry=*/false, p.actor);
        UE_LOGI("pc-parts-drill: walking to %ls at (%.0f,%.0f,%.0f)", L::PartComponent(part_), p.at.X, p.at.Y, p.at.Z);
        phase_ = Phase::Walk;
        return State::Working;
    }
    if (phase_ == Phase::Walk) {
        const int state = walk_ ? walk_->state.load() : 2;
        if (state == 0) return State::Working;
        walk_.reset();
        if (state == 2)
            return sidesAsked_ && WalkToAnotherSide(me, p) ? State::Working : Fail("the walk to the part did not arrive");
        grab_ = std::make_unique<D::AimedGrab>(me, p.actor);
        grab_->ByUseKey();
        grab_->BySight();
        phase_ = Phase::Grab;
        return State::Working;
    }
    if (phase_ == Phase::Grab) {
        const D::GrabState gs = grab_->Tick();
        if (gs == D::GrabState::Working) return State::Working;
        if (gs == D::GrabState::Failed) {
            if (grab_->NoAim() && WalkToAnotherSide(me, p)) return State::Working;
            grabMissed_ = !grab_->NoAim();
            hidden_ = grab_->NoAim();
            return Fail(grab_->Why());
        }
        UE_LOGI("pc-parts-drill: %ls is in the hand after %d fan pose(s)", L::PartComponent(part_), grab_->AimPoses());
        return Grabbed(me, p.actor);
    }
    if (phase_ == Phase::CarryWalk) {
        const int state = walk_ ? walk_->state.load() : 2;
        if (state == 0) return State::Working;
        walk_.reset();
        if (state == 2) {
            if (carry_ >= carryTo_.size() || D::Grabbing(me) != p.actor) return Fail("the carry did not arrive");
            UE_LOGI("pc-parts-drill: the carry of %ls was stopped, going to stand %zu of %zu", L::PartComponent(part_),
                    carry_ + 1, carryTo_.size());
            CarryOn(p.actor);
            return State::Working;
        }
        // A throw goes at the floor before the thrower, so it ends within the cable's reach.
        ue_wrap::FRotator view{};
        if (kind_ == Kind::Throw && ArmNow() != Arm::Rest && E::TryGetActorRotation(me, view))
            E::SetControlRotation(E::GetController(me), ue_wrap::FRotator{kThrowPitchDeg, view.Yaw, 0.f});
        coop::dev::drill_ground::Restart(hand_);
        phase_ = Phase::InHand;
    }
    // The hand pulls the part after the walker: let go on arrival, it fell half way, onto the chair.
    if (D::Grabbing(me) != p.actor) return Fail("the walk dropped the part");
    if (!coop::dev::drill_ground::Stable(hand_, p.at, /*bodyAtRest=*/true, kHandTicks)) return State::Working;
    if (kind_ == Kind::Throw) {
        if (!coop::dev::drill_hand::PressFire(me)) return Fail("the fire key's handler did not run");
        if (D::Grabbing(me) == p.actor) return Fail("the hand still holds it after the fire key");
        UE_LOGI("pc-parts-drill: %ls is thrown from (%.0f,%.0f,%.0f)", L::PartComponent(part_), p.at.X, p.at.Y, p.at.Z);
        kind_ = Kind::None;
        return State::Done;
    }
    if (kind_ == Kind::HoldClear) {
        UE_LOGI("pc-parts-drill: %ls is held still at (%.0f,%.0f,%.0f)", L::PartComponent(part_), p.at.X, p.at.Y, p.at.Z);
        kind_ = Kind::None;
        return State::Done;
    }
    if (!D::CallOnPlayer(me, L"dropGrabObject")) return Fail("dropGrabObject did not run");
    UE_LOGI("pc-parts-drill: %ls is let go at (%.0f,%.0f,%.0f)", L::PartComponent(part_), p.at.X, p.at.Y, p.at.Z);
    kind_ = Kind::None;
    return State::Done;
}

}  // namespace coop::dev::pc_parts_drill::detail

// coop/dev/laptop_power_walk.cpp -- see coop/dev/laptop_power_walk.h.

#include "coop/dev/laptop_power_walk.h"

#include "coop/dev/director/director.h"
#include "coop/dev/director/routes.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/laptop.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>

namespace coop::dev::laptop_power_walk {
namespace {

namespace D = coop::director;
namespace L = ue_wrap::laptop;

constexpr float kRingCm = 100.f;       // the stands about the computer
constexpr int   kStands = 8;
constexpr float kReachCm = 60.f;       // a stand's own arrival
constexpr float kNearCm = 250.f;       // flat distance from the computer that counts as beside it, under the host's 400
constexpr int   kDeadlineS = 400;      // the walk's own bound: a fresh game starts far from the base

}  // namespace

Walk::State Walk::Fail(const char* why) {
    why_ = why;
    state_ = State::Failed;
    walk_.reset();
    return state_;
}

bool Walk::Start(std::size_t stand) {
    walk_ = D::StartBackgroundWalk(stands_[stand], kReachCm, kDeadlineS);
    return walk_ != nullptr;
}

Walk::State Walk::Poll() {
    if (state_ != State::Working) return state_;
    void* const me = coop::players::Registry::Get().Local();
    if (!walk_) {
        void* const computer = L::EnsureResolved() ? L::Instance() : nullptr;
        if (!me || !computer || !ue_wrap::engine::TryGetActorLocation(computer, at_))
            return Fail("there is no player or no computer to walk to");
        stands_ = D::ReachableStandpoints(me, at_, kRingCm, kStands, kReachCm, &at_.Z);
        if (stands_.empty()) return Fail("no NavMesh route reaches a stand about the computer");
        stand_ = 0;
        UE_LOGI("laptop-power-walk: walking to the computer at (%.0f,%.0f,%.0f), %zu stands reachable", at_.X, at_.Y,
                at_.Z, stands_.size());
        if (!Start(stand_)) return Fail("the walk did not start");
        return state_;
    }
    const int walked = walk_->state.load();
    if (walked == 0) return state_;
    ue_wrap::FVector pos{};
    if (walked == 1 && me && ue_wrap::engine::TryGetActorLocation(me, pos) &&
        std::hypot(pos.X - at_.X, pos.Y - at_.Y) <= kNearCm) {
        UE_LOGI("laptop-power-walk: beside the computer");
        state_ = State::Reached;
        walk_.reset();
        return state_;
    }
    if (++stand_ < stands_.size() && Start(stand_)) return state_;
    return Fail("no stand about the computer was reached");
}

void Walk::Reset() {
    if (walk_ && walk_->state.load() == 0) D::CancelBackgroundWalk(*walk_);
    walk_.reset();
    stands_.clear();
    stand_ = 0;
    why_ = "";
    state_ = State::Working;
}

}  // namespace coop::dev::laptop_power_walk

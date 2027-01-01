// coop/dev/desk_stand.cpp -- see coop/dev/desk_stand.h.

#include "coop/dev/desk_stand.h"

#include "coop/dev/director/director.h"
#include "physmods_drill_detail.h"  // SlotAt, SlotFacing

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_nav.h"

#include <cmath>

namespace coop::dev {
namespace {

namespace D  = coop::director;
namespace E  = ue_wrap::engine;
namespace PD = coop::dev::physmods_drill::detail;

constexpr float kStandReachCm = 50.f;
constexpr float kOpenCm = 50.f;  // a stand is on a slot's open side when it is at least this far out of the desk

}  // namespace

DeskStand::State DeskStand::Tick(void* player, int slot, float distCm, float sideCm) {
    if (!walk_) {
        ue_wrap::FVector at{}, mine{}, stand{}, facing{};
        if (!PD::SlotAt(slot, at) || !E::TryGetActorLocation(player, mine)) return State::Walking;
        const bool open = !ownSide_ && PD::SlotFacing(slot, facing);
        float dx = open ? facing.X : mine.X - at.X, dy = open ? facing.Y : mine.Y - at.Y;
        const float len = std::sqrt(dx * dx + dy * dy);
        if (len > 1.e-3f) { dx /= len; dy /= len; } else { dx = 1.f; dy = 0.f; }
        const ue_wrap::FVector want{at.X + dx * distCm - dy * sideCm, at.Y + dy * distCm + dx * sideCm, at.Z};
        const bool floor = E::ProjectToNav(player, want, ue_wrap::FVector{150.f, 150.f, 250.f}, &stand);
        if (!floor || (open && (stand.X - at.X) * dx + (stand.Y - at.Y) * dy < kOpenCm)) {
            if (open) {
                UE_LOGW("[%s] no floor on the open side of slot %d: the stand is on this client's side", tag_, slot);
                ownSide_ = true;
                return State::Walking;
            }
            why_ = "no NavMesh stand before the desk";
            return State::Failed;
        }
        UE_LOGI("[%s] the stand for slot %d at (%.1f, %.1f, %.1f) is (%.1f, %.1f, %.1f), %hs", tag_, slot, at.X, at.Y,
                at.Z, stand.X, stand.Y, stand.Z, open ? "on its open side" : "on this client's side");
        walk_ = D::StartBackgroundWalk(stand, kStandReachCm, 180);
        return State::Walking;
    }
    const int state = walk_->state.load();
    if (state != 2) return state == 1 ? State::There : State::Walking;
    ue_wrap::FVector facing{};
    if (!ownSide_ && PD::SlotFacing(slot, facing)) {
        UE_LOGW("[%s] no way to the open side of slot %d (%hs): the stand is on this client's side", tag_, slot,
                walk_->goal.failReason);
        walk_.reset();
        ownSide_ = true;
        return State::Walking;
    }
    why_ = walk_->goal.failReason;
    return State::Failed;
}

void DeskStand::Cancel() {
    if (walk_) D::CancelBackgroundWalk(*walk_);
    walk_.reset();
    ownSide_ = false;
}

}  // namespace coop::dev

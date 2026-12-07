// coop/dev/build_state_probe_place.cpp -- where the building-state probe's acts stand: the client's puppet as the host
// sees it, and the lanes ahead of it; see coop/dev/build_state_probe.h.

#include "build_state_probe_detail.h"

#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

namespace coop::dev::build_state_probe::detail {
namespace {

constexpr float kAheadCm = 350.f;   // the first lane is this far ahead of the client's puppet
constexpr float kLiftCm = 150.f;    // and this far above its feet, so props stand in air and rest on nothing
constexpr float kLaneCm = 250.f;    // each lane is this far to the side of the one before

}  // namespace

bool Anchor(ue_wrap::FVector& at, ue_wrap::FVector& forward) {
    void* puppet = coop::puppet_drive::Puppet(1).GetActor();
    if (!puppet || !ue_wrap::reflection::IsLive(puppet) || !ue_wrap::engine::TryGetActorLocation(puppet, at))
        return false;
    forward = ue_wrap::engine::GetActorForwardVector(puppet);
    return true;
}

ue_wrap::FVector Spot(const ue_wrap::FVector& at, const ue_wrap::FVector& forward, int lane) {
    return {at.X + forward.X * kAheadCm, at.Y + forward.Y * kAheadCm + static_cast<float>(lane) * kLaneCm,
            at.Z + kLiftCm};
}

}  // namespace coop::dev::build_state_probe::detail

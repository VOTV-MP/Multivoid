// coop/player/guest_view.cpp -- see coop/player/guest_view.h.

#include "coop/player/guest_view.h"

#include "coop/player/hit_judge.h"  // FacingCosine, kFacingCosine
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"

#include <cmath>
#include <cstdint>

namespace coop::guest_view {

bool SlotLooksToward(int slot, const ue_wrap::FVector& at, float maxCm) {
    if (slot < 0 || slot >= coop::players::kMaxPeers) return false;
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    if (!rp || !rp->valid() || !rp->HasPose()) return false;
    ue_wrap::FVector eye{};
    if (!rp->TryGetEyePosition(eye)) return false;
    if (!(std::hypot(at.X - eye.X, at.Y - eye.Y, at.Z - eye.Z) <= maxCm)) return false;
    return coop::hit_judge::FacingCosine(rp->GetLatestAimDirection(), eye, at) >= coop::hit_judge::kFacingCosine;
}

}  // namespace coop::guest_view

// coop/player/client_sight.cpp -- see coop/player/client_sight.h.

#include "coop/player/client_sight.h"

#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>

namespace coop::client_sight {

bool AnyLooksAt(const ue_wrap::FVector& at, float cm) {
    constexpr float kRad = 0.0174532925f;
    constexpr float kCosHalf = 0.5f;   // 60 degrees either side
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
        ue_wrap::FVector eye{};
        if (!rp || !rp->valid() || !ue_wrap::engine::TryGetActorLocation(rp->GetActor(), eye)) continue;
        const float x = at.X - eye.X, y = at.Y - eye.Y, z = at.Z - eye.Z;
        const float dist = std::sqrt(x * x + y * y + z * z);
        if (dist > cm) continue;
        if (dist < 100.f) return true;
        const ue_wrap::FRotator aim = rp->GetSyncedAimRotation();
        const float cp = std::cos(aim.Pitch * kRad);
        const float dot = x * cp * std::cos(aim.Yaw * kRad) + y * cp * std::sin(aim.Yaw * kRad) + z * std::sin(aim.Pitch * kRad);
        if (dot > dist * kCosHalf) return true;
    }
    return false;
}

}  // namespace coop::client_sight

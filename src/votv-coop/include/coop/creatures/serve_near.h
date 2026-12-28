// coop/creatures/serve_near.h -- a body the host runs, which measures from player 0, is served to the player nearest it (HOST).
//
// served_player answers one actor's player-0 reads with one client's puppet. Here the living player nearest a place is chosen
// for it, as they stand at the call: the host's own player by dropping the record. Game thread.

#pragma once

#include "coop/creatures/served_player.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <cstdint>

namespace coop::served_player {

// The slot of the living player nearest `at`, 0 for the host's own or for nobody.
inline uint8_t NearestSlot(const ue_wrap::FVector& at) {
    auto& reg = coop::players::Registry::Get();
    uint8_t best = 0;
    float bestSq = 3.4e38f;
    ue_wrap::FVector p{};
    const auto distSq = [&] { return (p.X - at.X) * (p.X - at.X) + (p.Y - at.Y) * (p.Y - at.Y) + (p.Z - at.Z) * (p.Z - at.Z); };
    if (void* const me = reg.Local(); me && ue_wrap::engine::TryGetActorLocation(me, p)) bestSq = distSq();
    for (uint8_t slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        coop::RemotePlayer* const rp = reg.Puppet(slot);
        if (!rp || !rp->valid() || !rp->HasPose() || reg.LifeOf(slot) != coop::players::PuppetLife::Alive || !rp->TryGetLocation(p)) continue;
        if (const float d = distSq(); d < bestSq) bestSq = d, best = slot;
    }
    return best;
}

// `actor`'s player-0 reads through `seams` answer the player nearest `at`. False while a seam is not ready: they read the host.
inline bool ServeNearest(void* actor, const ue_wrap::FVector& at, uint8_t seams) {
    const uint8_t slot = NearestSlot(at);
    if (slot != 0) return Serve(actor, slot, seams);
    Unserve(actor);
    return true;
}

}  // namespace coop::served_player

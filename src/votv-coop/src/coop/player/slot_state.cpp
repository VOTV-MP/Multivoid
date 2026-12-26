// coop/player/slot_state.cpp -- see coop/player/slot_state.h.

#include "coop/player/slot_state.h"

#include "coop/net/protocol.h"
#include "coop/player/level_visit.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/sleep_sync.h"

#include "ue_wrap/actors/sleep.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/engine/engine.h"

namespace coop::slot_state {

uint8_t Mine() { return coop::players::Registry::Get().LocalPeerId(); }

bool PlaceOf(int slot, ue_wrap::FVector& out) {
    auto& reg = coop::players::Registry::Get();
    if (slot < 0 || slot >= coop::players::kMaxPeers) return false;
    if (slot == Mine()) return reg.Local() && ue_wrap::engine::TryGetActorLocation(reg.Local(), out);
    coop::RemotePlayer* const rp = reg.Puppet(static_cast<uint8_t>(slot));
    return rp && rp->HasPose() && rp->GetActor() && ue_wrap::engine::TryGetActorLocation(rp->GetActor(), out);
}

bool Lives(int slot) {
    if (slot < 0 || slot >= coop::players::kMaxPeers) return false;
    if (slot != Mine()) return coop::players::Registry::Get().LifeOf(static_cast<uint8_t>(slot)) == coop::players::PuppetLife::Alive;
    float health = 0.f;
    return ue_wrap::vitals::Read(ue_wrap::vitals::Field::Health, &health) && health > 0.f;
}

bool About(int slot, ue_wrap::FVector& out) {
    if (!Lives(slot) || !PlaceOf(slot, out) || out.Z < coop::level_visit::kVisitFloorZ) return false;
    if (slot == Mine()) return !coop::level_visit::Visiting() && !ue_wrap::sleep::IsDreaming() && !coop::sleep_sync::LocalInBed();
    return !coop::level_visit::SlotBelow(slot) && coop::sleep_sync::PeerState(slot) == coop::net::SleepPeerState::Awake;
}

}  // namespace coop::slot_state

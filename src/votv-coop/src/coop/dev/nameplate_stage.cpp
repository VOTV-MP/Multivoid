// coop/dev/nameplate_stage.cpp -- see coop/dev/nameplate_stage.h.

#include "coop/dev/nameplate_stage.h"

#include "coop/dev/director/director.h"
#include "coop/dev/director/peer_stand.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/teleport_client.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>
#include <cstdio>

namespace coop::dev::nameplate_stage {
namespace {

namespace E = ue_wrap::engine;

constexpr uint64_t kStageBoundMs = 60000;   // from the move's start to the host standing at its stand
constexpr float kLandedCm = 150.f;          // the teleport has landed when the host stands this near the stand it was sent to

float Dist(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

}  // namespace

State Step(Move& move, int slot, uint64_t sinceMs, uint64_t nowMs, const char* logTag, uint64_t tick, char* why, size_t whyLen) {
    void* const player = coop::players::Registry::Get().Local();
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    ue_wrap::FVector victim{}, me{};
    const bool readable = player && rp && rp->valid() && rp->GetActor() && rp->TryGetLocation(victim) &&
                          E::TryGetActorLocation(player, me);
    if (readable && !move.sent) {
        for (const coop::director::PeerStand& st : coop::director::PeerStands(player, me, victim)) {
            if (st.slot != slot) continue;
            coop::teleport_client::ApplyArgs args{};
            args.locX = st.at.X;
            args.locY = st.at.Y;
            args.locZ = st.at.Z;
            args.rotYaw = coop::director::LookAt(st.at, victim).Yaw;
            if (!coop::teleport_client::ApplyLocally(args)) {
                std::snprintf(why, whyLen, "the game's teleport to the stand beside client %d reported failure", slot);
                return State::Invalid;
            }
            move.sent = true;
            move.stand = st.at;
            UE_LOGW("%s stage tick=%llu: the host is sent beside client %d, to (%.0f,%.0f,%.0f) from (%.0f,%.0f,%.0f)", logTag,
                    static_cast<unsigned long long>(tick), slot, static_cast<double>(st.at.X), static_cast<double>(st.at.Y),
                    static_cast<double>(st.at.Z), static_cast<double>(me.X), static_cast<double>(me.Y), static_cast<double>(me.Z));
            return State::Going;
        }
        std::snprintf(why, whyLen, "no stand beside client %d passed the director's tests", slot);
        return State::Invalid;
    }
    if (readable && move.sent && Dist(me, move.stand) <= kLandedCm) return State::Stood;
    if (nowMs - sinceMs > kStageBoundMs) {
        std::snprintf(why, whyLen, "the host did not stand beside client %d within %llu s (%s)", slot,
                      static_cast<unsigned long long>(kStageBoundMs / 1000),
                      move.sent ? "the teleport has not landed" : "a place is unreadable");
        return State::Invalid;
    }
    return State::Going;
}

}  // namespace coop::dev::nameplate_stage

// coop/dev/director/peer_stand.cpp -- see coop/dev/director/peer_stand.h.

#include "coop/dev/director/peer_stand.h"

#include "coop/dev/director/stand_check.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/slot_count.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>
#include <cstdio>

namespace coop::director {
namespace {

namespace E = ue_wrap::engine;
namespace R = ue_wrap::reflection;

constexpr float kRingCm = 175.f;          // from the player: beside it, outside both capsules and an arm's reach of it
// A player this close to the goal, flat, has no side toward it; the side toward the walker is the first then.
constexpr float kAtGoalCm = 100.f;

// The first of the eight ring points, `dir` (a flat unit vector) first, that passes the stand check (stand_check.h).
bool Stand(void* walker, const ue_wrap::FVector& peer, float feetZ, float dx, float dy, ue_wrap::FVector* out,
           const char** why) {
    // The side toward `dir`, then each way round by 45 degrees, nearest first, the far side last.
    constexpr float kCos[8] = {1.f, 0.70710678f, 0.70710678f, 0.f, 0.f, -0.70710678f, -0.70710678f, -1.f};
    constexpr float kSin[8] = {0.f, 0.70710678f, -0.70710678f, 1.f, -1.f, 0.70710678f, -0.70710678f, 0.f};
    *why = "no NavMesh floor on any side";
    for (int i = 0; i < 8; ++i) {
        const float rx = dx * kCos[i] - dy * kSin[i];
        const float ry = dx * kSin[i] + dy * kCos[i];
        const ue_wrap::FVector at{peer.X + rx * kRingCm, peer.Y + ry * kRingCm, peer.Z};
        if (CheckedStand(walker, at, feetZ, &peer, out, why)) return true;
    }
    return false;
}

std::string Label(uint8_t slot, const std::wstring& nick) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "slot %u", static_cast<unsigned>(slot));
    // "..." is the nickname before the peer's Join lands: it names nobody.
    if (nick.empty() || nick == L"...") return buf;
    return std::string(buf) + " (" + coop::text::ToUtf8(nick) + ")";
}

}  // namespace

std::vector<PeerStand> PeerStands(void* walker, const ue_wrap::FVector& from, const ue_wrap::FVector& goal) {
    std::vector<PeerStand> out;
    const float halfH = E::GetActorCharacterHalfHeight(walker);
    if (!(halfH > 0.f)) {
        UE_LOGW("director: no stand beside a player -- the walker's capsule could not be read");
        return out;
    }
    auto& reg = coop::players::Registry::Get();
    for (uint8_t slot = 0; slot < coop::players::kMaxPeers; ++slot) {
        coop::RemotePlayer* const p = reg.Puppet(slot);
        if (!p) continue;
        // A puppet no pose has placed stands at its spawn placeholder, which says nothing of where the player is.
        ue_wrap::FVector peer{};
        void* const actor = p->GetActor();
        if (!p->valid() || !p->HasPose() || !actor || !R::IsLive(actor) || !p->TryGetLocation(peer)) continue;
        const std::string label = Label(slot, p->GetNickname());
        // The side toward the goal; a player standing at the goal has none, so the side toward the walker.
        float dx = goal.X - peer.X, dy = goal.Y - peer.Y;
        if (std::hypot(dx, dy) < kAtGoalCm) { dx = from.X - peer.X; dy = from.Y - peer.Y; }
        const float len = std::hypot(dx, dy);
        if (len < kAtGoalCm) { dx = 1.f; dy = 0.f; }
        else { dx /= len; dy /= len; }
        const float ph = E::GetActorCharacterHalfHeight(actor);
        // The player's feet: its capsule's half-height under its centre (the walker's own when the puppet's does not read).
        const float feetZ = peer.Z - (ph > 0.f ? ph : halfH);
        ue_wrap::FVector at{};
        const char* why = "";
        if (!Stand(walker, peer, feetZ, dx, dy, &at, &why)) {
            UE_LOGI("director: no stand beside %s: %s", label.c_str(), why);
            continue;
        }
        out.push_back({slot, label, at});
    }
    return out;
}

}  // namespace coop::director

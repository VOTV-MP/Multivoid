// coop/dev/director/peer_stand.cpp -- see coop/dev/director/peer_stand.h.

#include "coop/dev/director/peer_stand.h"

#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/slot_count.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_nav.h"

#include <cmath>
#include <cstdio>

namespace coop::director {
namespace {

namespace E = ue_wrap::engine;
namespace R = ue_wrap::reflection;

constexpr float kRingCm = 175.f;          // from the player: beside it, outside both capsules and an arm's reach of it
// The NavMesh query box, as shelter_spot's: small horizontally so a projection cannot slide to another room, tall
// enough that the pivot's height need not be exact.
constexpr float kNavExtentHorizCm = 40.f;
constexpr float kNavExtentVertCm  = 250.f;
// How far the stand's floor may be from the player's feet. One storey is about 3 m: a point on the floor below or
// above is another level, a step, a slope or a seated pawn's height is not.
constexpr float kSameLevelCm = 120.f;
// Gap kept between the two capsules, as shelter_spot's kClearanceCm.
constexpr float kClearanceCm = 25.f;
// The capsule's column: a trace from its top to this far under the floor hits no solid higher than the floor's own
// roughness, or a prop, a door or a vehicle stands where the body would land.
constexpr float kColumnBelowCm = 30.f;
constexpr float kFloorRoughCm  = 30.f;
// A player this close to the goal, flat, has no side toward it; the side toward the walker is the first then.
constexpr float kAtGoalCm = 100.f;

float Flat(const ue_wrap::FVector& a, const ue_wrap::FVector& b) { return std::hypot(a.X - b.X, a.Y - b.Y); }

// What a body cannot stand in: level geometry, doors and physics props (EObjectTypeQuery 0 WorldStatic, 1 WorldDynamic,
// 3 PhysicsBody; a pawn is not in the set).
bool ColumnClear(void* walker, const ue_wrap::FVector& floor, float halfH, const char** why) {
    constexpr uint8_t kSolid[3] = {0, 1, 3};
    ue_wrap::trace::Hit hit;
    if (!ue_wrap::trace::LineHitForObjects(walker, {floor.X, floor.Y, floor.Z + 2.f * halfH},
                                           {floor.X, floor.Y, floor.Z - kColumnBelowCm}, kSolid, 3, nullptr, 0, &hit)) {
        *why = "the capsule's column could not be traced";
        return false;
    }
    if (hit.blocked && hit.point.Z > floor.Z + kFloorRoughCm) {
        *why = "something solid stands in the capsule's column";
        return false;
    }
    return true;
}

// The first of the eight ring points, `dir` (a flat unit vector) first, that passes the tests of peer_stand.h.
bool Stand(void* walker, const ue_wrap::FVector& peer, float feetZ, float halfH, float radius, float dx, float dy,
           ue_wrap::FVector* out, const char** why) {
    // The side toward `dir`, then each way round by 45 degrees, nearest first, the far side last.
    constexpr float kCos[8] = {1.f, 0.70710678f, 0.70710678f, 0.f, 0.f, -0.70710678f, -0.70710678f, -1.f};
    constexpr float kSin[8] = {0.f, 0.70710678f, -0.70710678f, 1.f, -1.f, 0.70710678f, -0.70710678f, 0.f};
    *why = "no NavMesh floor on any side";
    for (int i = 0; i < 8; ++i) {
        const float rx = dx * kCos[i] - dy * kSin[i];
        const float ry = dx * kSin[i] + dy * kCos[i];
        const ue_wrap::FVector at{peer.X + rx * kRingCm, peer.Y + ry * kRingCm, peer.Z};
        ue_wrap::FVector floor{};
        if (!E::ProjectToNav(walker, at, {kNavExtentHorizCm, kNavExtentHorizCm, kNavExtentVertCm}, &floor)) continue;
        if (std::fabs(floor.Z - feetZ) > kSameLevelCm) { *why = "the NavMesh floor is on another level"; continue; }
        if (Flat(floor, peer) < 2.f * radius + kClearanceCm) { *why = "the NavMesh floor is inside the player's capsule"; continue; }
        const char* column = nullptr;
        if (!ColumnClear(walker, floor, halfH, &column)) { *why = column; continue; }
        *out = {floor.X, floor.Y, floor.Z + halfH};   // the capsule's centre stands one half-height over the floor
        return true;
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
    const float halfH  = E::GetActorCharacterHalfHeight(walker);
    const float radius = E::GetActorCharacterRadius(walker);
    if (!(halfH > 0.f) || !(radius > 0.f)) {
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
        if (!Stand(walker, peer, feetZ, halfH, radius, dx, dy, &at, &why)) {
            UE_LOGI("director: no stand beside %s: %s", label.c_str(), why);
            continue;
        }
        out.push_back({slot, label, at});
    }
    return out;
}

}  // namespace coop::director

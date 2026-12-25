// coop/session/join_placement.cpp -- see coop/session/join_placement.h.

#include "coop/session/join_placement.h"

#include "coop/items/player_inventory_sync.h"
#include "coop/player/shelter_spot.h"
#include "coop/session/net_pump.h"  // IsInAnnouncedWorld
#include "coop/session/teleport_client.h"
#include "ue_wrap/actors/inventory.h"  // ResolveSaveSlot
#include "ue_wrap/actors/vitals.h"     // WritePlayerTransform
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/world/daynightcycle.h"

#include <cstdint>
#include <cstdio>

namespace coop::join_placement {
namespace {

namespace N = ue_wrap::profile::name;
namespace PIS = coop::player_inventory_sync;

// The last day number a world still counts as a fresh game, whose joiner appears at the KPP gate where a
// new game's host starts; from the next day on the joiner appears beside the base's bed.
constexpr int32_t kFreshGameLastDay = 2;

struct Place {
    bool  owed = false;
    bool  profile = false;  // the spot below, else the start point
    float x = 0.f, y = 0.f, z = 0.f, yaw = 0.f;
};
Place g_place;

void PutAtProfilePose(const Place& p) {
    coop::teleport_client::ApplyLocally({p.x, p.y, p.z, 0.f, p.yaw, 0.f});
    // Where the game's own check for a player behind geometry sends them: the gate until now.
    const bool noted = ue_wrap::vitals::WritePlayerTransform(ue_wrap::inventory::ResolveSaveSlot(), p.x, p.y, p.z, p.yaw);
    UE_LOGI("join_placement: placed at the profile's pose (%.0f, %.0f, %.0f) yaw=%.0f%s", p.x, p.y, p.z, p.yaw,
            noted ? "" : " -- playerTransform NOT written");
}

void PutAtStartPoint(void* pawn) {
    int32_t hour = 0, minute = 0, day = 0;
    const bool dayRead = ue_wrap::daynightcycle::ReadSavedTime(hour, minute, day);
    const bool freshGame = dayRead && day <= kFreshGameLastDay;
    coop::shelter_spot::Target t;
    if (freshGame)
        t = {coop::shelter_spot::Kind::KppFallback, N::kKPPSpawnX, N::kKPPSpawnY, N::kKPPSpawnZ};
    else
        t = coop::shelter_spot::Choose(pawn);
    coop::teleport_client::ApplyLocally({t.x, t.y, t.z, 0.f, 0.f, 0.f});
    char rule[48];
    if (freshGame)     std::snprintf(rule, sizeof rule, "the KPP gate (day %d, a fresh game)", day);
    else if (dayRead)  std::snprintf(rule, sizeof rule, "the base bed (day %d)", day);
    else               std::snprintf(rule, sizeof rule, "the base bed (the day unread)");
    UE_LOGI("join_placement: placed at the start point, %s: %s (%.0f, %.0f, %.0f)",
            rule, coop::shelter_spot::KindName(t.kind), t.x, t.y, t.z);
}

}  // namespace

void Owe() {
    Place p;
    switch (PIS::TakeJoinPlacement(p.x, p.y, p.z, p.yaw)) {
    case PIS::JoinPlacement::ProfilePose:
        p.owed = p.profile = true;
        UE_LOGI("join_placement: the profile's pose is owed, paid once the world is ready");
        break;
    case PIS::JoinPlacement::StartPoint:
        // A second body before the payment: the profile's place was taken by the first one and is still owed.
        if (g_place.owed && g_place.profile) return;
        p.owed = true;
        UE_LOGI("join_placement: the start point is owed, paid once the world is ready");
        break;
    case PIS::JoinPlacement::AtHost:
        UE_LOGI("join_placement: left where the transferred save put it, the host's position (join_at_host)");
        break;
    }
    g_place = p;
}

void PayWhenReady(void* pawn) {
    // A world change's re-announce holds the payment too, so a swapped world's body waits for that world's own announce.
    if (!g_place.owed || !pawn || !coop::net_pump::IsInAnnouncedWorld(pawn)) return;
    const Place p = g_place;
    g_place = {};
    if (p.profile) PutAtProfilePose(p);
    else           PutAtStartPoint(pawn);
}

bool Owed() { return g_place.owed; }

void Forget() { g_place = {}; }

}  // namespace coop::join_placement

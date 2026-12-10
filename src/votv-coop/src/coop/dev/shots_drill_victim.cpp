// coop/dev/shots_drill_victim.cpp -- see coop/dev/shots_drill.h. The hosted_hit arm: the shooter (slot 1) fires a hosted shot
// at the watcher's player (slot 2), which the host's shot actor strikes, and the watcher's own machine must take the hit
// ONCE (coop/player/player_damage delivers a puppet's hit by a host-made shot actor to its owner, as a nameless hit).
//   shooter: stands beside the victim's puppet, brought there by the director's stand beside a peer (peer_stand.h) through
//     the game's own teleport when the victim is not already near, and aims at the puppet's place.
//   victim (the watcher): holds no invincibility (the other arms' guard does), takes its baseline when it says it is ready,
//     and at the host's DONE the verdict is the hits its own machine applied and its health: exactly one hit, and a fall.
// Its red is the host's caller family off (shots_hosted_family_off): the hit is refused as before, nothing reaches the victim,
// and the arm must say '[SHOTS-DRILL] FAIL watcher arm=hosted_hit ... no hit reached this player'.

#include "shots_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/dev/director/director.h"
#include "coop/dev/director/peer_stand.h"
#include "coop/player/player_hit.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/teleport_client.h"

#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace coop::dev::shots_drill::detail {

namespace E = ue_wrap::engine;
using Vec = ue_wrap::FVector;

namespace {

// The shooter needs no stage when the victim's puppet already stands this near (a fresh game starts both at the same gate).
constexpr float kNearCm = 600.f;
// The teleport has landed when the shooter stands this near the stand it was sent to.
constexpr float kLandedCm = 150.f;

struct Victim {
    uint32_t hits0 = 0;
    float    health0 = -1.f;
    bool     based = false;
    bool     sent = false;
    Vec      stand{};
};
Victim g_v;

float Dist(const Vec& a, const Vec& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

bool VictimPuppetAt(Vec& at) {
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(kWatcherSlot);
    return rp && rp->valid() && rp->GetActor() && rp->TryGetLocation(at);
}

}  // namespace

StageResult StageBesideVictim(void* player, Vec& aim, const char*& why) {
    Vec victim{};
    if (!VictimPuppetAt(victim)) {
        why = "the victim's puppet is not readable here";
        return StageResult::Waiting;   // the join's pose has not arrived: the step's own bound decides
    }
    Vec me{};
    if (!E::TryGetActorLocation(player, me)) {
        why = "the shooter's own place is unreadable";
        return StageResult::Waiting;
    }
    if (!g_v.sent && Dist(me, victim) <= kNearCm) {
        aim = victim;
        return StageResult::Ready;
    }
    if (!g_v.sent) {
        const std::vector<coop::director::PeerStand> stands = coop::director::PeerStands(player, me, victim);
        for (const coop::director::PeerStand& st : stands) {
            if (st.slot != kWatcherSlot) continue;
            coop::teleport_client::ApplyArgs args{};
            args.locX = st.at.X;
            args.locY = st.at.Y;
            args.locZ = st.at.Z;
            args.rotYaw = coop::director::LookAt(st.at, victim).Yaw;
            if (!coop::teleport_client::ApplyLocally(args)) {
                why = "the game's teleport reported failure";
                return StageResult::Failed;
            }
            g_v.sent  = true;
            g_v.stand = st.at;
            return StageResult::Waiting;
        }
        why = "no stand beside the victim passed the director's tests";
        return StageResult::Failed;
    }
    if (Dist(me, g_v.stand) > kLandedCm) {
        why = "the teleport has not landed yet";
        return StageResult::Waiting;
    }
    aim = victim;
    return StageResult::Ready;
}

void VictimBase() {
    g_v.hits0 = coop::player_hit::AppliedCount();
    float h = -1.f;
    g_v.based = ue_wrap::vitals::Read(ue_wrap::vitals::Field::Health, &h);
    g_v.health0 = g_v.based ? h : -1.f;
}

// The victim's verdict: more than one hit is a fault at once. At the host's DONE, which says whether it delivered the hit or
// refused it (its own counters), a refused hit is the fault, and a delivered one is waited for (it is in flight) and then
// must have fallen the health.
VictimState VictimCheck(bool done, bool hostRefused, char* text, size_t n) {
    const uint32_t hits = coop::player_hit::AppliedCount() - g_v.hits0;
    if (hits > 1) {
        std::snprintf(text, n, "this player took %u hits from one hosted shot", static_cast<unsigned>(hits));
        return VictimState::Fail;
    }
    if (!done) return VictimState::Ok;
    if (hostRefused) {
        std::snprintf(text, n, "no hit reached this player: the host refused the shot actor's hit instead of delivering it");
        return VictimState::Fail;
    }
    if (hits == 0) return VictimState::Wait;
    float h = -1.f;
    if (!g_v.based || !ue_wrap::vitals::Read(ue_wrap::vitals::Field::Health, &h)) {
        std::snprintf(text, n, "this player's health is unreadable");
        return VictimState::Fail;
    }
    if (!(h < g_v.health0)) {
        std::snprintf(text, n, "the hit was applied once and the health did not fall (%.1f to %.1f)",
                      static_cast<double>(g_v.health0), static_cast<double>(h));
        return VictimState::Fail;
    }
    return VictimState::Ok;
}

void VictimReset() { g_v = Victim{}; }

}  // namespace coop::dev::shots_drill::detail

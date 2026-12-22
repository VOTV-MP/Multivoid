// coop/dev/atv_spawn_near.cpp -- see coop/dev/atv_spawn_near.h.

#include "atv_spawn_near.h"  // co-located private header (src tree, not include/)

#include "coop/interactables/atv_sync.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/devices/atv_rig.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_nav.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace coop::dev::atv_spawn_near {

namespace E = ue_wrap::engine;

bool SpawnAtNav(void* world, const ue_wrap::FVector& point, Spawned& out) {
    void* cls = ue_wrap::object_index::ClassByName(L"ATV_C");
    if (!cls) {
        out.what = "the ATV's class is not loaded";
        out.want = "ATV_C";
        std::snprintf(out.got, sizeof(out.got), "no class");
        return false;
    }
    if (!E::ProjectToNav(world, point, {kProjectCm, kProjectCm, kProjectCm}, &out.onMesh)) {
        out.what = "the spawn point did not project to the navmesh";
        out.want = "a NavMesh point";
        out.noNav = true;
        std::snprintf(out.got, sizeof(out.got), "no NavMesh point within %.0f cm of (%.0f,%.0f,%.0f)", kProjectCm,
                      point.X, point.Y, point.Z);
        return false;
    }
    const ue_wrap::FVector loc{out.onMesh.X, out.onMesh.Y, out.onMesh.Z + kLiftCm};
    out.actor = E::SpawnActor(cls, loc);
    if (!out.actor) {
        out.what = "the ATV did not spawn";
        out.want = "an ATV";
        std::snprintf(out.got, sizeof(out.got), "no actor");
        return false;
    }
    return true;
}

namespace {

constexpr float kClearCm = 700.f;   // the spawn point is this far, on the ground plane, from every player
constexpr float kRingsCm[] = {2000.f, 1500.f, 1000.f, 700.f};   // from the base ATV, the farthest first
constexpr int kBearings = 8;
constexpr int kCandidates = static_cast<int>(sizeof(kRingsCm) / sizeof(kRingsCm[0])) * kBearings;

float Flat(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y;
    return std::sqrt(dx * dx + dy * dy);
}

// Whether `p` is clear of the host's player and of every puppet this peer holds.
bool ClearOfPlayers(const ue_wrap::FVector& p, const ue_wrap::FVector& host) {
    if (Flat(p, host) < kClearCm) return false;
    for (uint8_t i = 0; i < coop::players::kMaxPeers; ++i) {
        coop::RemotePlayer* r = coop::players::Registry::Get().Puppet(i);
        ue_wrap::FVector at{};
        if (r && r->valid() && r->actor() && E::TryGetActorLocation(r->actor(), at) && Flat(p, at) < kClearCm) return false;
    }
    return true;
}

constexpr float kLaneRingsCm[] = {2000.f, 1500.f, 1000.f, 700.f, 3000.f, 4500.f, 6000.f};
constexpr int kHeadings = 16;
constexpr float kLaneBodyCm = 90.f;       // the sweep's radius: the ATV's half width and a hand
constexpr float kLaneBodyLiftCm = 130.f;  // the sweep's centre over the ground, so a slope inside kLaneStepZCm is not a hit
constexpr float kRouteEndCm = 150.f;      // a route that ends farther from the place does not reach it
constexpr uint8_t kSolid[] = {0, 1, 3};   // WorldStatic, WorldDynamic, PhysicsBody

// How far from `from`, a NavMesh point, the ground along (dx, dy) can be driven, up to `laneCm`.
float LaneFrom(void* world, const ue_wrap::FVector& from, float dx, float dy, float laneCm) {
    ue_wrap::FVector last = from;
    float reached = 0.f;
    while (reached < laneCm) {
        const float next = reached + kLaneStepCm;
        ue_wrap::FVector at{};
        if (!E::ProjectToNav(world, {from.X + dx * next, from.Y + dy * next, last.Z}, {30.f, 30.f, 2.f * kLaneStepZCm}, &at)) break;
        if (std::fabs(at.Z - last.Z) > kLaneStepZCm) break;
        ue_wrap::trace::Hit hit;
        if (!ue_wrap::trace::SphereHitForObjects(world, {last.X, last.Y, last.Z + kLaneBodyLiftCm},
                                                 {at.X, at.Y, at.Z + kLaneBodyLiftCm}, kLaneBodyCm, kSolid, 3, nullptr, 0, &hit) ||
            hit.blocked)
            break;
        last = at;
        reached = next;
    }
    return reached;
}

bool RouteReaches(void* world, const ue_wrap::FVector& from, const ue_wrap::FVector& to) {
    std::vector<ue_wrap::FVector> route;
    return E::FindNavPath(world, from, to, route) && !route.empty() && Flat(route.back(), to) <= kRouteEndCm;
}

}  // namespace

bool FindLane(const std::wstring& baseKey, float laneCm, ue_wrap::FVector& ground, float& yaw, std::string& why) {
    void* me = coop::players::Registry::Get().Local();
    coop::atv_sync::TableView tv;
    ue_wrap::FVector mine{}, base{};
    if (!me || !E::TryGetActorLocation(me, mine) || !coop::atv_sync::ReadTable(baseKey, tv) || !E::TryGetActorLocation(tv.actor, base)) {
        why = "the host's player or the base ATV does not read";
        return false;
    }
    float longest = 0.f;
    int places = 0, unreached = 0;
    for (const float ring : kLaneRingsCm) {
        for (int b = 0; b < kBearings; ++b) {
            const float a = static_cast<float>(b) * 6.2831853f / static_cast<float>(kBearings);
            const ue_wrap::FVector pt{base.X + ring * std::cos(a), base.Y + ring * std::sin(a), base.Z};
            ue_wrap::FVector at{};
            // The far rings may lie up or down the hill.
            if (!E::ProjectToNav(me, pt, {kProjectCm, kProjectCm, kProjectCm + 0.2f * ring}, &at) || !ClearOfPlayers(at, mine)) continue;
            ++places;
            for (int h = 0; h < kHeadings; ++h) {
                const float deg = static_cast<float>(h) * 360.f / static_cast<float>(kHeadings);
                const float rad = deg * 6.2831853f / 360.f;
                const float lane = LaneFrom(me, at, std::cos(rad), std::sin(rad), laneCm);
                if (lane > longest) longest = lane;
                if (lane < laneCm) continue;
                if (!RouteReaches(me, base, at)) {
                    ++unreached;
                    break;
                }
                ground = at;
                yaw = deg;
                UE_LOGI("atv_spawn_near: at (%.0f,%.0f,%.0f), %.0f degrees, %.0f cm of open ground, %.0f cm from the base ATV (place %d)",
                        static_cast<double>(at.X), static_cast<double>(at.Y), static_cast<double>(at.Z), static_cast<double>(deg),
                        static_cast<double>(lane), static_cast<double>(ring), places);
                return true;
            }
        }
    }
    why = "none of " + std::to_string(places) + " places around the base ATV has, on a route, " + std::to_string(static_cast<int>(laneCm)) +
          " cm of open ground ahead; the longest is " + std::to_string(static_cast<int>(longest)) + " cm, and " +
          std::to_string(unreached) + " with enough are reached by no route";
    return false;
}

bool SpawnFacingLane(const std::wstring& baseKey, float laneCm, ue_wrap::CachedObjRef& out, std::string& why) {
    void* cls = ue_wrap::object_index::ClassByName(L"ATV_C");
    ue_wrap::FVector at{};
    float yaw = 0.f;
    if (!cls) why = "the ATV's class does not read";
    if (!cls || !FindLane(baseKey, laneCm, at, yaw, why)) return false;
    const ue_wrap::FVector loc{at.X, at.Y, at.Z + kLiftCm};
    const ue_wrap::FRotator rot{0.f, yaw, 0.f};
    void* const atv = E::BeginDeferredSpawn(cls, loc, rot);
    if (!atv || !E::FinishDeferredSpawn(atv, loc, rot)) {
        if (atv) E::DestroyActor(atv);
        why = "the ATV did not spawn";
        return false;
    }
    out.Set(atv);
    return true;
}

bool PutBackingLane(const std::wstring& key, float laneCm, std::string& why) {
    ue_wrap::FVector at{};
    float yaw = 0.f;
    coop::atv_sync::TableView tv;
    if (!FindLane(key, laneCm, at, yaw, why)) return false;
    if (coop::atv_sync::ReadTable(key, tv) && ue_wrap::atv_rig::TeleportRig(tv.actor, {at.X, at.Y, at.Z + kLiftCm}, {0.f, yaw + 180.f, 0.f}) &&
        ue_wrap::atv_rig::SetRigVelocity(tv.actor, {}, {}))
        return true;
    why = "the ATV was not put at its lane";
    return false;
}

bool SpawnApart(const std::wstring& baseKey, ue_wrap::CachedObjRef& out, std::string& why, int& next) {
    void* me = coop::players::Registry::Get().Local();
    coop::atv_sync::TableView tv;
    ue_wrap::FVector mine{}, base{};
    if (!me || !E::TryGetActorLocation(me, mine) || !coop::atv_sync::ReadTable(baseKey, tv) ||
        !E::TryGetActorLocation(tv.actor, base)) {
        why = "the host's player or the base ATV does not read a place";
        return false;
    }
    for (; next < kCandidates; ++next) {
        const float ring = kRingsCm[next / kBearings];
        const float a = static_cast<float>(next % kBearings) * 6.2831853f / static_cast<float>(kBearings);
        const ue_wrap::FVector pt{base.X + ring * std::cos(a), base.Y + ring * std::sin(a), base.Z + kLiftCm};
        if (!ClearOfPlayers(pt, mine)) continue;
        Spawned sp;
        if (SpawnAtNav(me, pt, sp)) {
            out.Set(sp.actor);
            ++next;
            return true;
        }
        if (!sp.noNav) {
            why = std::string(sp.what) + ": " + sp.got;
            return false;
        }
    }
    why = "no NavMesh point at any of 8 bearings and 4 distances from the base ATV is clear of the players";
    return false;
}

Key KeyOf(void* atv, std::wstring* key, const char** why) {
    const std::wstring k = ue_wrap::atv::GetKeyString(atv);
    coop::atv_sync::TableView t;
    if (!coop::atv_sync::AnnounceableAtvKey(k) || !coop::atv_sync::ReadTable(k, t)) return Key::Wait;
    for (const wchar_t c : k) {
        if (c >= 128 || c == L' ') {
            *why = "a space or a non-ASCII char";
            return Key::Bad;
        }
    }
    *key = k;
    return Key::Ok;
}

}  // namespace coop::dev::atv_spawn_near

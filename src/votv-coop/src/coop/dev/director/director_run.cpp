// coop/dev/director/director_run.cpp -- the bot-director scenario entry: WALKED GRAB.
// Resolves the possessed player, picks an OPEN chipPile (straightest NavMesh route in a
// distance band), sets the goal, then runs the brain (ControlManager + the walked-grab
// process set) to grab it. Env-gated (VOTVCOOP_RUN_DIRECTOR_WALKGRAB=1), role=Host / solo.
// Greppable "director: VERDICT".

#include "coop/dev/director/director.h"
#include "coop/dev/director/routes.h"

#include "coop/player/players_registry.h"
#include "coop/props/prop_element_tracker.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

namespace coop::director {
namespace {
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace GT = ue_wrap::game_thread;
namespace PT = coop::prop_element_tracker;

float HorizDist(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y;
    return std::sqrt(dx * dx + dy * dy);
}

constexpr float kMinPileCm     = 250.f;
constexpr float kMaxPileCm     = 5000.f;
// The routes are asked of the nearest piles by straight line, a batch at a time, and the first batch with a reachable one
// decides: a pile off the NavMesh (on a shelf) must not end the pick while a reachable one stands farther. At most
// kMaxRouted piles are asked (the NavMesh query is dear).
constexpr size_t kBatch        = 10;
constexpr size_t kMaxRouted    = 40;
}  // namespace

bool PickReachablePile(void* player, float minCm, float maxCm, DirectorGoal& goal,
                       const ue_wrap::FVector* awayFrom, float awayMinCm) {
    if (!player || !R::IsLive(player)) return false;
    PT::ReSeedKnownKeyedProps(nullptr);   // eid-bind like chippile
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(player, at)) {
        UE_LOGW("director: the player's location could not be read -- aborting");
        return false;
    }
    struct Cand { void* pile; ue_wrap::FVector pos; float dist; };
    std::vector<Cand> cands;
    int refused = 0;  // in the band but nearer `awayFrom` than awayMinCm
    const int32_t n = R::NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        void* o = R::ObjectAt(i);
        if (!o || !R::IsLive(o) || !ue_wrap::prop::IsChipPile(o)) continue;
        if (R::NameStartsWith(R::NameOf(o), L"Default__")) continue;
        ue_wrap::FVector p{};
        if (!E::TryGetActorLocation(o, p)) continue;   // unreadable: no candidate
        const float dist = HorizDist(p, at);
        if (dist < minCm || dist > maxCm) continue;
        if (awayFrom && HorizDist(p, *awayFrom) < awayMinCm) { ++refused; continue; }
        cands.push_back({ o, p, dist });
    }
    if (cands.empty()) {
        if (refused > 0)
            UE_LOGW("director: every chipPile in the %.0f-%.0fcm band (%d) lies nearer than %.0fcm (flat) to the point "
                    "to keep away from -- aborting", minCm, maxCm, refused, awayMinCm);
        else
            UE_LOGW("director: no chipPile in the %.0f-%.0fcm band -- aborting", minCm, maxCm);
        return false;
    }
    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.dist < b.dist; });
    // Score by TOTAL ROUTE LENGTH (not point count): a pile in genuinely open space has a route ~=
    // its straight distance, while a pile behind a wall winds far around (measured: a
    // 553cm-straight pile had a 24m NavMesh detour that straight-steer could not traverse). Prefer
    // the shortest actual walk, and REJECT a pile whose route detours > 3x its straight distance.
    float bestLen = 1e30f;
    for (size_t from = 0; from < cands.size() && from < kMaxRouted && !goal.targetActor; from += kBatch) {
        const size_t to = (std::min)({from + kBatch, cands.size(), kMaxRouted});
        for (size_t i = from; i < to; ++i) {
            const Cand& c = cands[i];
            // GRAB-REACHABILITY: the route must END within grab distance of the pile. A pile up on a
            // desk/shelf sits far off the navmesh -- the bot reaches the route-end but never the pile
            // (measured: a pile 833cm out whose route ended 500cm short -> ungrabbable).
            float len = 0.f;
            if (!RouteInLegs(player, at, c.pos, 160.f, &len)) continue;
            // Among grab-reachable piles, prefer the SHORTEST actual walk (doors are fine -- Goto opens
            // them + re-paths through).
            if (len < bestLen) { bestLen = len; goal.targetActor = c.pile; goal.targetPos = c.pos; }
        }
    }
    if (!goal.targetActor) {   // no grab-reachable pile -- honest: this save has none in the open
        UE_LOGW("director: NO grab-reachable chipPile (all sit off the navmesh / behind locked doors) "
                "-- aborting; needs a pile in open reachable space (spawn one / cleaner save)");
        if (refused > 0)
            UE_LOGW("director: %d more chipPile(s) in the band were refused as nearer than %.0fcm (flat) to the point "
                    "to keep away from", refused, awayMinCm);
        return false;
    }
    UE_LOGI("director: goal pile=%p pos=(%.0f,%.0f,%.0f) straight=%.0fcm routeLen=%.0fcm",
            goal.targetActor, goal.targetPos.X, goal.targetPos.Y, goal.targetPos.Z,
            HorizDist(goal.targetPos, at), bestLen >= 1e30f ? -1.f : bestLen);
    if (awayFrom)
        UE_LOGI("director: the pick kept %.0fcm (flat) from (%.0f,%.0f,%.0f): %d pile(s) in the band refused",
                awayMinCm, awayFrom->X, awayFrom->Y, awayFrom->Z, refused);

    return true;
}

void RunWalkGrabDirector() {
    UE_LOGI("director: walked-grab scenario -- +20 s settle for the world to load");
    ::Sleep(20000);

    // Resolve a possessed local player.
    struct Rsv { void* player = nullptr; };
    auto rsv = std::make_shared<Rsv>();
    {
        int waited = 0;
        while (waited < 60) {
            const int r = GT::RunAndWait([rsv](std::atomic<int>& d) {
                void* p = coop::players::Registry::Get().Local();
                if (p && R::IsLive(p) && E::GetController(p)) { rsv->player = p; d.store(1); }
                else d.store(2);
            });
            if (r == GT::kTaskFaulted) { UE_LOGW("director: the player's game-thread task faulted -- aborting"); return; }
            if (r == 1) break;
            ::Sleep(1000); ++waited;
        }
        if (!rsv->player) { UE_LOGW("director: no possessed local player -- aborting"); return; }
    }

    DirectorGoal goal;
    goal.walkFromHere = true;   // this scenario's verdict is the director's own walk and grab, so no stage
    const int picked = GT::RunAndWait([rsv, &goal](std::atomic<int>& d) {
        d.store(PickReachablePile(rsv->player, kMinPileCm, kMaxPileCm, goal) ? 1 : 2);
    });
    if (picked == GT::kTaskFaulted) { UE_LOGW("director: the pile pick's game-thread task faulted -- aborting"); return; }
    if (picked != 1) return;

    // Build the brain + run it.
    ControlManager mgr;
    AddWalkGrabProcesses(mgr, goal);
    const bool ok = mgr.Run(goal, /*maxSeconds=*/150);   // never-give-up: grind the boxes for the full window
    UE_LOGI("director: VERDICT walkgrab grabbed=%d (%s) reason=%s | drop-input-seam-faithful=%d",
            goal.grabbed ? 1 : 0, ok ? "DONE" : "FAILED", goal.grabbed ? "grabbed" : goal.failReason,
            DidClearHandUseEffectFallback() ? 0 : 1);
}

DWORD WINAPI WalkGrabDirectorThread(LPVOID /*arg*/) {
    RunWalkGrabDirector();
    return 0;
}

}  // namespace coop::director

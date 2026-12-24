// coop/creatures/npc_adoption.cpp -- see coop/creatures/npc_adoption.h for the contract.

#include "coop/creatures/npc_adoption.h"

#include "coop/element/mirror_manager.h"
#include "coop/element/mirror_managers.h"  // PropMirrors/NpcMirrors/WaMirrors
#include "coop/element/npc.h"
#include "coop/element/registry.h"
#include "coop/element/identity_create.h"   // the single NPC mirror create funnel (Inc A)
#include "coop/element/mirror_defer.h"      // SetHostHidden
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/creatures/creature_class.h"
#include "coop/creatures/creature_show_copy.h"  // OnMirrorBound
#include "coop/creatures/kerfur_dress_sync.h"  // OnMirrorBound: an Omega's outfit the host said before the bind
#include "coop/creatures/npc_mirror.h"
#include "coop/creatures/npc_mirror_brain.h"  // PrepareBirth / SetUpPresentation: a parked family's twin has its brain off
#include "coop/creatures/npc_ride.h"  // a stored ride is applied to the adopted twin
#include "coop/creatures/npc_sync.h"
#include "coop/world/creature_event_relay.h"  // OnMirrorBound: the host's event count for a new mirror
#include "coop/props/remote_prop_spawn.h"  // HasLoadTailQuiesced -- shared save-load-tail quiescence signal
#include "coop/props/join_membership_sweep.h"  // anti-smear: claim+sweep
#include "coop/dev/atv_riders_join_hold.h"  // the ATV riders drill holds a rejoined watcher's binds
#include "coop/dev/kerfur_census.h"  // DIAGNOSTIC: re-arm the kerfur census on world-ready / session-end
#include "coop/dev/show_red.h"       // [dev] the creature shows' drill's red arm
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/core/hot_path_guard.h"  // UE_ASSERT_GAME_THREAD -- the no-mutex contract tripwire
#include "npc_mirror_families.h"  // src-local: ParkMirror, the install's park by the class's row
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

namespace coop::npc_adoption {
namespace {

namespace R = ue_wrap::reflection;

// One pending save-persisted NPC awaiting its local twin. Game-thread-only state (no mutex).
struct Pending {
    uint32_t     eid;
    std::wstring classW;
    void*        actorClass;    // client-resolved UClass (stable -- classes are not GC'd)
    float        locX, locY, locZ;     // host pose at announce (multi-twin disambiguation)
    float        rotPitch, rotYaw, rotRoll;
    bool         hostHidden;           // the host's copy is hidden: the twin is when bound
    std::chrono::steady_clock::time_point armedAt;
    // Scans this entry survived. A join-path twin is materialized BEFORE the EntitySpawn arrives,
    // so an adoption should bind on poll #1; the bind and fresh-spawn logs carry this count, which
    // is how a live log shows an adoption that did not.
    int polls = 0;
};

std::vector<Pending> g_pending;
std::chrono::steady_clock::time_point g_lastScan{};
bool g_snapshotDelivered = false;
bool g_ghostSwept        = false;
std::unordered_set<uint32_t> g_boundTwins;  // this world's eids bound to the client's own save twin

constexpr int kPollIntervalMs = 200;    // 5 Hz scan WHILE pending; zero cost otherwise
// LAST-RESORT backstop only. The primary gate is HasLoadTailQuiesced() -- the prop+NPC load-tail
// quiescence signal, itself deadline-capped inside world_load_episode's probe -- and it fires first
// on every real join. A short timeout here would fire BEFORE the async live-save load has
// materialized the kerfur twins, and the adoption would fresh-spawn a mirror that then duplicates
// the late-loading twin. 60 s is longer than the sweep deadline, so quiescence always wins and this
// only guards the pathological case where quiescence never signals at all.
constexpr int kAdoptTimeoutMs = 60000;

using coop::element::NpcMirrors;   // canonical accessor (coop/element/mirror_managers.h)

inline long long MsSince(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now() - t).count();
}

// Bind an existing local actor as the host mirror for `eid` -- the camera-safe adoption: the actor
// is the client's own FULLY-INITIALIZED save-kerfur, so a later K2_DestroyActor cascades its cam
// child exactly as the host's does (structural, not a fix-up). Parks it
// host-driven. Returns true on success (false leaves the entry pending for the next scan).
bool BindAsMirror(uint32_t eid, void* obj, const std::wstring& classW, bool hostHidden) {
    if (!coop::element::CreateOrAdoptNpcMirror(static_cast<coop::element::ElementId>(eid), obj, classW,
                                            /*senderSlot=*/-1)) {
        UE_LOGW("npc-adopt: CreateOrAdoptNpcMirror(eid=%u) failed for local actor %p -- retry/fallback",
                eid, obj);
        return false;
    }
    if (hostHidden && !coop::dev::show_red::BornShown())  // [dev] red bornshown
        coop::mirror_defer::SetHostHidden(eid, obj, true);
    // The twin's BeginPlay ran as the client's own creature, so its setEvent(true) is registered: the relay
    // retracts it and applies the host's count.
    coop::creature_event_relay::OnMirrorBound(static_cast<coop::element::ElementId>(eid), obj);
    // A twin of a parked family is a mirror from here on: marked, so its armed timers and resumes fire into refused
    // entries (its BeginPlay ran as the client's own creature), and given the presentation that BeginPlay set up.
    coop::npc_mirror_brain::PrepareBirth(obj);
    coop::npc_mirror_brain::SetUpPresentation(obj, coop::npc_mirror_brain::Origin::Adopted);
    // Parked as a spawned mirror is, by its class's row: host-driven, no local AI (the kerfur's looping timers survive a
    // tick-disable, so the park neutralizes them).
    coop::npc_mirror_brain::ParkMirror(obj, static_cast<coop::element::ElementId>(eid));
    // An adopted twin is never hidden: a ride the stamp stored before this bind is applied now.
    coop::npc_ride::OnMirrorBound(static_cast<coop::element::ElementId>(eid));
    coop::kerfur_dress_sync::OnMirrorBound(static_cast<uint32_t>(eid));   // an Omega's outfit the host said before this bind
    coop::creature_show_copy::OnMirrorBound(static_cast<uint32_t>(eid));  // what the host showed of it before this bind
    g_boundTwins.insert(eid);
    return true;
}

// A candidate local actor found in the GUObjectArray scan (one walk feeds all pending entries).
struct Cand { void* obj; void* cls; float x, y, z; };

// The object index's walk of one pending class: a live, untracked instance that is no class default and has a
// location is a candidate. It creates and destroys nothing, as the index's callback contract asks.
struct CandSink {
    std::vector<Cand>*               cands;
    const std::unordered_set<void*>* tracked;
};
void ConsiderCandidate(void* ctx, void* obj, int32_t /*index*/) {
    auto* sink = static_cast<CandSink*>(ctx);
    if (!obj || sink->tracked->count(obj) > 0 || !R::IsLive(obj)) return;
    if (R::NameStartsWith(R::NameOf(obj), L"Default__")) return;
    ue_wrap::FVector loc{};
    if (!ue_wrap::engine::TryGetActorLocation(obj, loc)) return;
    sink->cands->push_back(Cand{obj, R::ClassOf(obj), loc.X, loc.Y, loc.Z});
}

// One throttled scan: collect untracked allowlisted NPC candidates, then bind each pending entry
// to its NEAREST same-class unclaimed candidate (multi-kerfur disambiguation), or fresh-spawn on
// timeout. Erases resolved entries from g_pending.
void ResolvePending() {
    // Tracked-actor set (already-bound mirrors -> never re-adopt).
    std::vector<coop::element::Npc*> mirrors;
    NpcMirrors().Snapshot(mirrors);
    std::unordered_set<void*> tracked;
    tracked.reserve(mirrors.size() * 2 + 1);
    for (coop::element::Npc* m : mirrors)
        // Liveness-guard (serial check): a mirror whose actor was freed (world-swap with no
        // EntityDestroy) holds a dangling pointer that could falsely match a recycled address.
        if (m && m->GetActor() && R::IsLiveByIndex(m->GetActor(), m->GetInternalIdx()))
            tracked.insert(m->GetActor());

    // ONE GUObjectArray walk -> candidates (the allowlist prefilter eliminates >99% before any
    // alloc; only a handful of real NPCs reach NameOf/TryGetActorLocation).
    std::vector<Cand> cands;
    // A candidate is used only by a pending entry of its exact class, so the walk is each pending class's own
    // instances, from the object index. While the index trails the engine (a level load's backlog) the whole
    // array is walked instead: about 40 ms a pass, five passes a second, which a joiner felt as stutter for the
    // seconds after its join cover dropped.
    // A scan that may fresh-spawn below (the load tail quiesced, or an entry timed out) acts on a miss, and that "no
    // twin" must be true now: Backlog() is zero only as of the last budgeted drain, so the index is drained whole
    // first (object_index.h: DrainAll answers a miss, never a tick; until then a scan drains nothing extra). A drain
    // that cannot run leaves the scan on the whole array.
    bool mayDecideMiss = coop::join_membership_sweep::HasLoadTailQuiesced();
    for (const Pending& e : g_pending)
        if (!mayDecideMiss && MsSince(e.armedAt) >= kAdoptTimeoutMs) mayDecideMiss = true;
    const bool drained = !mayDecideMiss || ue_wrap::object_index::DrainAll() != SIZE_MAX;
    const bool indexed =
        drained && ue_wrap::object_index::IsSeeded() && ue_wrap::object_index::Backlog() == 0;
    if (indexed) {
        CandSink sink{&cands, &tracked};
        std::vector<void*> walked;
        for (const Pending& e : g_pending) {
            if (!e.actorClass || std::find(walked.begin(), walked.end(), e.actorClass) != walked.end()) continue;
            walked.push_back(e.actorClass);
            // Exact by design: the pending entry names the host's class, and a twin is a copy of that class only.
            ue_wrap::object_index::ForEachInstance(e.actorClass, &ConsiderCandidate, &sink);
        }
    }
    static bool s_saidWalk = false;
    if (!s_saidWalk) {
        s_saidWalk = true;
        UE_LOGI("npc-adopt: the twin scan walks %s (%zu pending)", indexed ? "each pending class's instances"
                : "the whole object array, the index trailing the engine", g_pending.size());
    }
    const int32_t n = indexed ? 0 : R::NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        void* obj = R::ObjectAt(i);
        if (!obj) continue;
        void* cls = R::ClassOf(obj);
        if (!cls || !coop::creature_class::IsCreature(cls)) continue;  // fast lineage prefilter
        if (tracked.count(obj) > 0) continue;                            // already a mirror
        if (!R::IsLive(obj)) continue;
        if (R::NameStartsWith(R::NameOf(obj), L"Default__")) continue;    // CDO (alloc-free prefix test)
        ue_wrap::FVector loc{};
        if (!ue_wrap::engine::TryGetActorLocation(obj, loc)) continue;   // no read, no adoption candidate
        cands.push_back(Cand{obj, cls, loc.X, loc.Y, loc.Z});
    }

    // Match each pending entry to its nearest unclaimed same-class candidate; bind or time out.
    std::unordered_set<void*> claimed;
    for (size_t p = 0; p < g_pending.size();) {
        Pending& e = g_pending[p];
        ++e.polls;
        int   bestIdx = -1;
        float bestD2  = 0.0f;
        for (size_t c = 0; c < cands.size(); ++c) {
            if (cands[c].cls != e.actorClass) continue;             // exact skin class (same save)
            if (claimed.count(cands[c].obj) > 0) continue;          // taken by another entry
            const float dx = cands[c].x - e.locX;
            const float dy = cands[c].y - e.locY;
            const float dz = cands[c].z - e.locZ;
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (bestIdx < 0 || d2 < bestD2) { bestIdx = static_cast<int>(c); bestD2 = d2; }
        }
        bool resolved = false;
        if (bestIdx >= 0) {
            void* obj = cands[static_cast<size_t>(bestIdx)].obj;
            if (BindAsMirror(e.eid, obj, e.classW, e.hostHidden)) {
                claimed.insert(obj);
                UE_LOGI("npc-adopt: bound LOCAL save NPC actor=%p class='%ls' as host mirror eid=%u "
                        "(class-match, NO duplicate spawn; poll #%d, %lld ms after arm -- barrier "
                        "expectation: poll #1)",
                        obj, e.classW.c_str(), e.eid, e.polls, MsSince(e.armedAt));
                resolved = true;
            }
            // bind failed -> leave pending; retry next scan (do not consume the candidate).
        } else if (coop::join_membership_sweep::HasLoadTailQuiesced() ||
                   MsSince(e.armedAt) >= kAdoptTimeoutMs) {
            // No local twin -- and the save load tail has DRAINED (the divergence sweep fired,
            // HasLoadTailQuiesced), or the last-resort timeout elapsed. CRITICAL: quiescence waits
            // for the async ALLOWLISTED-NPC population to settle, not just the keyed props
            // (world_load_episode::CountLoadTailUnsettled_), because the kerfur twins respawn
            // SECONDS after the props' keys mint -- a prop-only gate lets this branch fresh-spawn a
            // mirror that then duplicates the late-arriving twin. With the NPC-aware gate every
            // blob twin is present by quiescence and is bound by the scan above (bestIdx>=0), so
            // this branch only ever fires for a twin that is GENUINELY absent -- a host kerfur
            // turned on AFTER the live-capture instant, which the blob has no record of -- where a
            // fresh mirror is correct rather than a duplicate.
            const bool quiesced = coop::join_membership_sweep::HasLoadTailQuiesced();
            if (!quiesced) {
                // TRIPWIRE: every join-path EntitySpawn arrives post-settle and the sweep latch
                // fires seconds later, so reaching the 60 s timeout BEFORE quiescence means the
                // probe/sweep chain wedged. Report, never trim.
                UE_LOGW("npc-adopt: TRIPWIRE -- last-resort timeout fired BEFORE load-tail quiescence "
                        "(eid=%u, %d polls) -- structurally unexpected under the join barrier; report "
                        "this log", e.eid, e.polls);
            }
            UE_LOGW("npc-adopt: eid=%u class='%ls' -- no local twin (%s; poll #%d, %lld ms after arm); "
                    "fresh-spawning a mirror",
                    e.eid, e.classW.c_str(),
                    quiesced ? "load tail quiesced (props+NPCs settled)" : "last-resort timeout",
                    e.polls, MsSince(e.armedAt));
            // A false return is final (a class whose spawner stamp is unknown is dropped, see Tick's header).
            coop::npc_mirror::SpawnFreshNpcMirror(e.classW, e.actorClass, e.eid,
                                                  e.locX, e.locY, e.locZ,
                                                  e.rotPitch, e.rotYaw, e.rotRoll, e.hostHidden);
            resolved = true;
        }
        if (resolved) {
            g_pending[p] = std::move(g_pending.back());  // swap-pop (order irrelevant)
            g_pending.pop_back();
        } else {
            ++p;
        }
    }
}

}  // namespace

void ArmAdoption(uint32_t eid, const std::wstring& classW, void* actorClass,
                 float locX, float locY, float locZ,
                 float rotPitch, float rotYaw, float rotRoll, bool hostHidden) {
    UE_ASSERT_GAME_THREAD("npc_adoption::ArmAdoption");  // no-mutex: g_pending is GT-only
    // Already bound as a mirror (a re-announce after a successful adopt)? Nothing to do.
    if (NpcMirrors().Get(static_cast<coop::element::ElementId>(eid)) != nullptr) return;
    const auto now = std::chrono::steady_clock::now();
    // Idempotent on eid: a connect re-announce refreshes the pose + re-arms the timeout.
    for (Pending& e : g_pending) {
        if (e.eid == eid) {
            e.classW = classW; e.actorClass = actorClass;
            e.locX = locX; e.locY = locY; e.locZ = locZ;
            e.rotPitch = rotPitch; e.rotYaw = rotYaw; e.rotRoll = rotRoll;
            e.hostHidden = hostHidden;
            e.armedAt = now;
            return;
        }
    }
    g_pending.push_back(Pending{eid, classW, actorClass, locX, locY, locZ,
                                rotPitch, rotYaw, rotRoll, hostHidden, now});
    UE_LOGI("npc-adopt: armed deferred adoption eid=%u class='%ls' (awaiting local twin)",
            eid, classW.c_str());
}

void Tick() {
    UE_ASSERT_GAME_THREAD("npc_adoption::Tick");  // no-mutex: g_pending + latches are GT-only
    auto* s = coop::npc_sync::GetSession();
    if (!s || s->role() == coop::net::Role::Host) return;  // client-only

    // (1) Resolve pending adoptions (throttled; only while entries exist). The ATV riders drill's hold keeps a rejoined
    // watcher's scan back until its first applied ATV stamp.
    if (!g_pending.empty() && !coop::dev::atv_riders_join_hold::BindHeld() && MsSince(g_lastScan) >= kPollIntervalMs) {
        g_lastScan = std::chrono::steady_clock::now();
        ResolvePending();
    }

    // (2) ONE-SHOT ghost sweep, only after the connect snapshot is fully delivered AND every armed
    // adoption has converged AND the save load tail has QUIESCED -- so a local twin is NEVER swept
    // before its adoption could bind, and a LATE-spawning untracked twin is present before the
    // sweep (which latches off forever) runs.
    //
    // g_pending.empty() alone is not enough to gate it. The async live-save load spawns a duplicate
    // active kerfur seconds after the real one is adopted, so a sweep firing the instant g_pending
    // drains finds 0, latches g_ghostSwept, and leaves that late twin as a follow-ghost. Gating on
    // the same load-tail quiescence the fresh-spawn above and the prop divergence sweep use makes
    // it wait until every late twin is present; it is deadline-capped in remote_prop_spawn, so it
    // cannot hang. Re-armed per OnClientWorldReady.
    if (g_snapshotDelivered && g_pending.empty() && !g_ghostSwept &&
        coop::npc_sync::IsInstalled() &&
        coop::join_membership_sweep::HasLoadTailQuiesced()) {
        g_ghostSwept = true;
        const int swept = coop::npc_mirror::DestroyUntrackedClientNpcs();
        UE_LOGI("npc-adopt: post-snapshot ghost sweep complete (%d untracked orphan(s) destroyed; "
                "adoption converged + load tail quiesced)", swept);
    }
}

bool GhostSweepDone() {
    UE_ASSERT_GAME_THREAD("npc_adoption::GhostSweepDone");
    return g_ghostSwept;
}

void OnSnapshotComplete() {
    UE_ASSERT_GAME_THREAD("npc_adoption::OnSnapshotComplete");
    // Marks the connect snapshot fully delivered. The one-shot ghost sweep (Tick) then fires only
    // after BOTH this flag and g_pending being empty -- every armed adoption converged. Runs for
    // every join including live-capture: ResolvePending's fresh-spawn is gated on
    // HasLoadTailQuiesced, which waits for the async NPC load too, so a still-loading local twin is
    // adopted rather than duplicated and the ghost sweep only ever sees genuine orphans.
    //
    // The sweep itself MUST NOT be inlined here. At the instant this sets g_snapshotDelivered,
    // g_pending is EMPTY -- the EntitySpawn->ArmAdoption tasks are game_thread::Post'd and still
    // queued. FIFO game-thread ordering guarantees they drain before a LATER Tick observes the
    // flag, so by then g_pending is filled and drained by adoption. Inline, the sweep would run
    // with g_pending empty and K2-destroy the client's own not-yet-adopted local save-kerfur.
    g_snapshotDelivered = true;
}

void OnClientWorldReady() {
    UE_ASSERT_GAME_THREAD("npc_adoption::OnClientWorldReady");
    // A fresh connect replay is about to deliver this world's EntitySpawns. First DROP stale
    // dead-actor mirrors from the prior world (a world gets one save replay, before its announce; a
    // mirror bound in a world since left survives the swap as a dangling Element and would block the
    // new world from re-mirroring/re-adopting the SAME host eid -- see
    // npc_mirror::PruneDeadClientMirrors). Then drop
    // any stale pending from a prior world and re-arm the latches so the new world re-adopts +
    // re-sweeps.
    coop::npc_mirror::PruneDeadClientMirrors();
    g_pending.clear();
    g_boundTwins.clear();
    g_snapshotDelivered = false;
    g_ghostSwept = false;
    coop::kerfur_census::Reset();  // DIAGNOSTIC: re-census the new world
}

void OnSessionEnd() {
    UE_ASSERT_GAME_THREAD("npc_adoption::OnSessionEnd");
    g_pending.clear();
    g_snapshotDelivered = false;
    g_ghostSwept = false;
    g_boundTwins.clear();
    coop::kerfur_census::Reset();  // DIAGNOSTIC
}

bool BoundTwin(uint32_t eid) { return g_boundTwins.count(eid) != 0; }

bool Awaits(const wchar_t* classW) {
    UE_ASSERT_GAME_THREAD("npc_adoption::Awaits");
    for (const Pending& e : g_pending)
        if (e.classW == classW) return true;
    return false;
}

}  // namespace coop::npc_adoption

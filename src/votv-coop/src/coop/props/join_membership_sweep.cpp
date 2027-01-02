// coop/props/join_membership_sweep.cpp -- see join_membership_sweep.h. The claim set records every
// actor the host snapshot bound (or this client announced) inside a bracket; at load-tail
// quiescence the sweep destroys the unclaimed part of the client's own save-loaded world, under a
// per-class completeness floor and a >50% valve.

#include "coop/props/join_membership_sweep.h"
#include "coop/session/world_load_episode.h"  // the load-tail quiescence probe

#include "coop/creatures/kerfur_entity.h"
#include "coop/creatures/kerfur_reconcile.h"
#include "coop/creatures/npc_sync.h"
#include "coop/dev/force_overdestroy_test.h"
#include "coop/dev/join_window_pos_trace.h"  // the keyed-prop join-window position trace
#include "coop/dev/pile_orphan_drill.h"      // [dev] the orphan drill reads the world at the sweep's two edges
#include "coop/dev/pile_twin_drill.h"        // [dev] the twin drill judges the two bindings at the same edges
#include "coop/dev/spawn_order_probe.h"
#include "coop/element/element.h"
#include "coop/element/mirror_managers.h"  // PropMirrors, the dead-actor mirror-row census
#include "coop/element/prop.h"             // coop::element::Prop (the PropMirrors snapshot element type)
#include "coop/element/quiescence_drain.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/player/hand_item.h"  // CollectHandAxisActors / IsHandAxisActor: what the sweep spares
#include "coop/player/players_registry.h"  // Registry::Local: the player whose grab the sweep releases
#include "coop/props/named_child.h"  // the base computer's parts, which join the universe
#include "coop/props/pile_spawn_bind.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/prop_lifecycle.h"
#include "coop/props/remote_prop.h"
#include "coop/props/save_identity_bind.h"
#include "coop/props/snapshot_census.h"
#include "coop/props/trash_native_hold.h"  // IsHeld: a body the join's load froze and no row bound
#include "coop/shots/shot_copies.h"  // IsCopy: what the sweep spares
#include "coop/element/mirror_defer.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::join_membership_sweep {

namespace P = ue_wrap::profile;
namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;

namespace {
// Claim tracking state, game thread only: armed, recorded and swept from the event_feed drain and
// the net_pump disconnect edge.
// Each with its SlotId at the claim: a successor at a claimed one's address is not claimed.
std::unordered_map<void*, R::SlotId> g_claimedActors;
// Actors THIS peer's own player deliberately created (the spawn menu, the toolgun). Not a claim:
// it owes nothing to a bracket and survives BeginClaimTracking. Emptied wherever a sweep has
// adjudicated the world, and at teardown, so it holds at most what one player made between two
// joins. See RecordSelfAuthored.
// Keyed by the actor with its SlotId at the record, so a successor at the same address is not spared.
std::unordered_map<void*, R::SlotId> g_selfAuthored;
bool g_claimTrackingActive = false;

// The deferred sweep: SnapshotComplete arms it, TickClientReconcile fires it once the load tail
// has quiesced. Game thread only.
bool g_sweepPending = false;                          // armed at SnapshotComplete; cleared when the sweep runs
bool g_sweepFired   = false;                          // sticky: set when the sweep runs, until re-armed (HasLoadTailQuiesced)
std::chrono::steady_clock::time_point g_sweepArmedAt{};  // fire-log timing only
// The lost-bracket backstop: after the announce (probe latched) the host's bracket normally
// arrives within a second. If no bracket produced a sweep inside this window (SnapshotBegin lost,
// host wedged), load-tail quiescence is declared without a doom sweep so every consumer (the
// steady drain, NPC adoption, the grab guards) un-sticks.
constexpr int kBracketFlakeMs = 30000;

// The host snapshot bound `actor` (exact key, fuzzy or fresh spawn), so the sweep spares it. One
// bool read when tracking is disarmed.
void RecordClaim(void* actor) {
    if (!g_claimTrackingActive || !actor) return;
    g_claimedActors[actor] = R::SlotOf(actor);
}

// Whether the open bracket claimed this very object; an entry of another object at its address is dropped here.
bool Claimed(void* actor) {
    const auto it = g_claimedActors.find(actor);
    if (it == g_claimedActors.end()) return false;
    if (R::IsSlotStill(actor, it->second)) return true;
    g_claimedActors.erase(it);
    return false;
}

// What the sweep spares however the bracket went, the one definition its two walks and the grab guard share. A
// per-player state actor (the inventory container) is this player's own save state, never host expressed: the sweep
// once destroyed the client's, which fataled at the next GC purge. A thing this peer's player made is not divergence
// (RecordSelfAuthored). The hand axis -- the local hotbar hand item and every remote hand mirror -- is player
// expression no snapshot names: a hand item taken before the load tail settled was destroyed here.
bool Spared(void* actor, const std::wstring& cls, bool onHandAxis) {
    if (onHandAxis) return true;
    // A shot's show copy (coop/shots/shot_copies) is display no snapshot names, and is never divergence.
    if (coop::shots::copies::IsCopy(actor)) return true;
    const auto it = g_selfAuthored.find(actor);
    if (it != g_selfAuthored.end() && R::IsSlotStill(actor, it->second)) return true;
    return coop::prop_lifecycle::IsPerPlayerPropClass(cls);
}
}  // namespace (file-local claim/sweep state)

void RecordClaimIfTracking(void* actor) {
    // The claim for the self-announce sites (Init, held-item and convert broadcasts): a
    // prop a client announces while a bracket is open cannot be in the host's already-enumerated
    // bracket, and unclaimed it would be destroyed at the sweep while the host keeps the mirror. A
    // claim is an entity expressed on the wire this bracket, in either direction.
    RecordClaim(actor);
}

void RecordSelfAuthored(void* actor) {
    // A DIFFERENT fact from a claim, and it is why this is a second record rather than a flag on the
    // first. A claim says "the host accounted for this actor in the bracket now open", so it is
    // scoped to that bracket and cleared when the next one opens. This says "this peer's own
    // player deliberately made this actor", which is true from the birth and owes nothing to any
    // bracket -- and the sweep's question is whether an actor is DIVERGENCE, which a thing the
    // player just made is not, whoever is mid-join.
    //
    // Measured, which is why it exists: a client's spawn-menu birth printed
    // `sweep-candidate=1 claim-tracking=0` one second before the bracket opened, so the claim at
    // its seam was a no-op and BeginClaimTracking would have cleared it anyway. What saved it that
    // run was the host's echo landing first; a slower round trip would not have.
    if (!actor) return;
    g_selfAuthored[actor] = R::SlotOf(actor);
}

void BeginClaimTracking() {
    g_claimedActors.clear();
    // g_selfAuthored deliberately SURVIVES: see RecordSelfAuthored. It is emptied where it stops
    // meaning anything -- when a sweep has adjudicated the world, and at teardown.
    g_claimTrackingActive = true;
    // A fresh bracket cancels a sweep pending from the prior one (a two-level load) and the fired
    // latch; SnapshotComplete re-arms.
    g_sweepPending = false;
    g_sweepFired = false;
    // The pile-bind candidates re-enumerate (stale entries would be dead pointers).
    coop::pile_spawn_bind::Reset();  // index only -- the deferred reconcile queues (quiescence_drain) survive the bracket
    // The prior bracket's completeness census goes; until this bracket's arrives HostCountForClass
    // is -1 and the floor is a no-op.
    coop::snapshot_census::Reset();
    // The read-only probes arm for this join.
    coop::dev::spawn_order_probe::ArmForJoin();
    coop::dev::join_window_pos_trace::ArmForJoin();
    UE_LOGI("join_membership_sweep: claim tracking ARMED (snapshot bracket open) -- "
            "unclaimed in-universe locals will be destroyed at SnapshotComplete");
}

void TakeComputerParts() {
    UE_ASSERT_GAME_THREAD("join_membership_sweep::TakeComputerParts");
    coop::named_child::NameLocal([](void* part) {
        coop::prop_element_tracker::MarkPropElement(part, ue_wrap::prop::GetInteractableKeyString(part), R::ClassNameOf(part),
                                                    coop::prop_element_tracker::EnrollSource::kPassiveCensus);
    });
}

// The one sweep, driven by TickClientReconcile once the load tail has quiesced.
static void RunDivergenceSweep_(void* localPlayer) {
    if (!g_claimTrackingActive) {
        // A SnapshotComplete without its Begin must not sweep with an empty claim set: that would
        // destroy every in-universe actor.
        UE_LOGW("join_membership_sweep: claim sweep requested but tracking is not armed -- skipping");
        return;
    }
    TakeComputerParts();
    coop::dev::pile_orphan_drill::NoteSweepBegin();  // [dev] the orphan drill's precondition (a latched bool read when off)
    coop::dev::pile_twin_drill::NoteSweepBegin();    // [dev] the twin drill reads the bindings (a latched bool read when off)
    // The universe is what the host snapshot can express a binding for: keyed interactables and the
    // keyless trash lineage (a chip pile or a garbage clump at rest, eid-expressed). Any other
    // keyless actor (a pre-Init Aprop_C) is outside it and never swept.
    // The keyed candidates are the client's own local Prop elements from the registry, never a
    // GUObjectArray scan: deletion by tracked membership, as MTA's CElementGroup iterates its
    // member list rather than the world. So a host-driven mirror is excluded at the source (a
    // kerfur prop mirror is never a save-load divergence), and a keyless transient is never a local
    // element. The trash lineage has no row on a client and comes from its own walk (below). The
    // >50% valve stays: an incomplete host bracket leaves most of the loaded world unclaimed, and
    // that is an incomplete snapshot, not a divergence. One registry snapshot, no per-actor mutex.
    std::vector<coop::element::Registry::ActorIdPair> propPairs;
    coop::element::Registry::Get().SnapshotActorsByType(
        coop::element::ElementType::Prop, propPairs);
    // The keyed churn re-bind: a keyed prop whose actor GC-churned mid-join leaves its mirror row
    // holding a dead pointer while the game re-creates a same-key twin; the re-create gets a fresh
    // local element and would be doomed as unclaimed, destroying a host-known entity (and the dead
    // row then mis-resolves a recycled address). The dead-actor keyed mirror rows are collected
    // once; the doom loop re-binds a candidate onto its orphaned row instead. The chipPile analogue
    // is the position re-bind in save_identity_bind.
    std::unordered_map<std::string, coop::element::ElementId> deadKeyedRows;
    {
        std::vector<coop::element::Prop*> rows;
        coop::element::PropMirrors().Snapshot(rows);
        for (coop::element::Prop* p : rows) {
            if (!p || !p->IsMirror()) continue;
            if (p->GetName().empty()) continue;  // keyless (chip) rows: the position lane owns them
            void* ra = p->GetActor();
            if (ra && p->HoldsLive(ra)) continue;  // live row -> not orphaned
            deadKeyedRows.emplace(p->GetName(), p->GetId());
        }
    }
    auto narrowAscii = [](const std::wstring& w) {
        std::string s; s.reserve(w.size());
        for (wchar_t c : w) s.push_back(static_cast<char>(c & 0xFF));
        return s;
    };
    int inClass = 0;        // live, non-mirror, LOCAL Prop Elements plus the unbound native trash (the membership universe)
    int claimedCount = 0;
    int sparedCount = 0;    // see Spared
    void* handAxis[1 + coop::players::kMaxPeers];
    const size_t handAxisN = coop::hand_item::CollectHandAxisActors(handAxis, 1 + coop::players::kMaxPeers);
    const auto onHandAxis = [&](void* obj) {
        for (size_t h = 0; h < handAxisN; ++h)
            if (handAxis[h] == obj) return true;
        return false;
    };
    std::vector<void*> doomed;
    doomed.reserve(propPairs.size());
    int unheldClumps = 0;             // unbound clumps the load catch never held (a lagging class index could miss one)
    std::vector<void*> heldUnbound;   // natives the join's load hold froze and no row bound (join with doomed after the floor)
    std::vector<std::wstring> doomedClass;  // Phase 0: class per doomed actor, parallel to `doomed`
    doomedClass.reserve(propPairs.size());
    std::unordered_map<std::wstring, int> doomedByClass;
    std::unordered_map<std::wstring, int> claimedByClass;  // Phase 0: claimed count per class (floor numerator)
    std::unordered_map<std::wstring, int> keylessSkippedByClass;
    for (const auto& pr : propPairs) {
        if (pr.mirror) {
            // Host-driven mirror -> not a save divergence (automatic kerfur exemption). A bound save
            // native is the host's entity this client holds, so it counts as claimed for its class (the
            // floor below compares the host's census with what is really bound) and stays in the universe
            // the >50% valve measures, or a handful of orphans against the unbound few would read as most
            // of it and abort the sweep. The count is one per bound native, so a stale bound mirror (the
            // host destroyed the pile after its census, its PropDestroy in flight) covers one failed
            // expression in that comparison; not fixed here.
            if (pr.actor && !coop::dev::force_overdestroy_test::BoundCountDisabledForTest() &&
                coop::prop_element_tracker::IsBoundMirrorNative(pr.actor)) {
                ++inClass;
                ++claimedCount;
                ++claimedByClass[R::ClassNameOf(pr.actor)];
            }
            continue;
        }
        if (!pr.actor) continue;
        if (!pr.Live()) continue;  // dead (no deref) -- the reaper owns it
        if (ue_wrap::prop::IsTrashActor(pr.actor)) continue;        // the fresh trash walk below owns every pile and clump, row or none
        ++inClass;
        void* a = pr.actor;
        // The class is read before the claimed check: the completeness floor counts claims per
        // class.
        const std::wstring acls = R::ClassNameOf(a);
        if (Claimed(a)) { ++claimedCount; ++claimedByClass[acls]; continue; }  // host-expressed / self-claimed -> converged, keep
        if (Spared(a, acls, onHandAxis(a))) { ++sparedCount; continue; }
        const std::wstring key = ue_wrap::prop::GetInteractableKeyString(a);
        if (key.empty() || key == L"None") {
            ++keylessSkippedByClass[acls];  // defensive tripwire: a tracked keyless non-pile should not exist post-quiescence
            continue;
        }
        // This unclaimed keyed local's key names an expressed identity whose row lost its actor: it
        // is that identity's re-create. The row is rebound onto it (the same drain-local-element
        // plus rebindInPlace path every save bind takes) and it counts as claimed.
        if (!deadKeyedRows.empty()) {
            auto dr = deadKeyedRows.find(narrowAscii(key));
            if (dr != deadKeyedRows.end()) {
                coop::prop_element_tracker::UnmarkKnownKeyedProp(a);  // drain the re-create's fresh LOCAL element
                // The position trace records the re-create before the re-bind.
                coop::dev::join_window_pos_trace::NoteRecreateRebind(key, static_cast<uint32_t>(dr->second), a);
                coop::remote_prop::RegisterPropMirror(dr->second, a, key, acls, /*senderSlot*/ 0,
                                                      /*rebindInPlace*/ true);
                ue_wrap::FVector rbLoc{};
                const bool rbRead = ue_wrap::engine::TryGetActorLocation(a, rbLoc);
                UE_LOGW("join_membership_sweep: keyed churn RE-BIND -- unclaimed '%ls' key='%ls' "
                        "loc=(%.1f,%.1f,%.1f)%s is the re-create of already-expressed eid=%u (mirror row held "
                        "a dead actor) -> row rebound, actor claimed, NOT doomed",
                        acls.c_str(), key.c_str(), rbLoc.X, rbLoc.Y, rbLoc.Z, rbRead ? "" : " (unread)",
                        static_cast<unsigned>(dr->second));
                deadKeyedRows.erase(dr);
                ++claimedCount;
                ++claimedByClass[acls];
                continue;
            }
        }
        doomed.push_back(a);
        doomedClass.push_back(acls);
        ++doomedByClass[acls];
    }
    // The index half: a client's save-loaded keyed props have no element row (the tracked keys are
    // their membership), so the row walk cannot see them. They are adjudicated here under
    // the same rules: claimed survive, the spared skipped, keyed-churn re-binds spared, the rest
    // doomed under the same per-class accounting. An actor with an element row belongs to the row
    // walk, so the two halves partition and nothing is counted twice.
    {
        std::vector<coop::prop_element_tracker::TrackedKeyEntry> keyedIdx;
        coop::prop_element_tracker::CollectTrackedKeyEntries(keyedIdx);
        int idxUniverse = 0, idxClaimed = 0, idxEvicted = 0;
        for (const auto& ke : keyedIdx) {
            if (!ke.actor) continue;
            if (!R::IsLiveAt(ke.actor, ke.slot)) {
                // A dead entry is evicted now: an element-less keyed entry has no registry row, so
                // the reaper never sees it; this sweep and DrainDeadTrackedKeys are its only
                // collectors.
                coop::prop_element_tracker::EvictTrackedKeyIfStale(ke.actor, ke.key);
                continue;
            }
            if (coop::element::Registry::Get().EidForActor(ke.actor) !=
                coop::element::kInvalidId) continue;                    // element-bound -> row walk's half
            ++inClass; ++idxUniverse;
            const std::wstring acls = R::ClassNameOf(ke.actor);
            if (Claimed(ke.actor)) {
                ++claimedCount; ++claimedByClass[acls]; ++idxClaimed;   // floor numerator keeps its semantics
                continue;
            }
            if (Spared(ke.actor, acls, onHandAxis(ke.actor))) { ++sparedCount; continue; }
            // A cached (actor, idx) pair can survive a slot recycle; only the live actor's current
            // key proves the entry still names it. A mismatch (an impostor or an un-reindexed
            // rekey) evicts the entry, never dooms; the live actor re-enters at the next census
            // walk. Paid only for would-be-doomed entries.
            const std::wstring liveKey = ue_wrap::prop::GetInteractableKeyString(ke.actor);
            if (liveKey != ke.key) {
                coop::prop_element_tracker::EvictTrackedKeyIfStale(ke.actor, ke.key);
                ++idxEvicted;
                continue;
            }
            // The keyed churn re-bind, as in the row walk.
            if (!deadKeyedRows.empty()) {
                auto dr = deadKeyedRows.find(narrowAscii(liveKey));
                if (dr != deadKeyedRows.end()) {
                    coop::dev::join_window_pos_trace::NoteRecreateRebind(
                        liveKey, static_cast<uint32_t>(dr->second), ke.actor);
                    coop::remote_prop::RegisterPropMirror(dr->second, ke.actor, liveKey, acls,
                                                          /*senderSlot*/ 0, /*rebindInPlace*/ true);
                    UE_LOGW("join_membership_sweep: keyed churn RE-BIND (index-half) -- unclaimed '%ls' "
                            "key='%ls' is the re-create of expressed eid=%u -> row rebound, claimed, NOT doomed",
                            acls.c_str(), liveKey.c_str(), static_cast<unsigned>(dr->second));
                    deadKeyedRows.erase(dr);
                    ++claimedCount;
                    ++claimedByClass[acls];
                    continue;
                }
            }
            doomed.push_back(ke.actor);
            doomedClass.push_back(acls);
            ++doomedByClass[acls];
        }
        if (idxUniverse > 0 || idxEvicted > 0) {
            UE_LOGI("join_membership_sweep: keyed index-half -- %d element-less keyed in universe "
                    "(%d claimed, %d stale entries evicted)", idxUniverse, idxClaimed, idxEvicted);
        }
    }
    // The trash half. A chip pile or a garbage clump at rest is keyless and rides the eid lane, and a
    // client mints no id for the host's, so no row names the unbound ones: they come from a fresh walk of
    // the object array (never the bracket's bind index, whose stored indices a purge churns), the one
    // CollectLiveTrashNatives the orphan census shares. Judged as element rows were: a bound mirror native is
    // the host's own and counted above, a claimed one is converged, the spared are skipped, a body the load
    // hold froze and no eid bound is held for the post-floor doom, the rest are doomed under the class floor,
    // which spares a pile whose host eid is still binding (the reconcile ran before this sweep and no
    // expression lands after it).
    if (!coop::dev::force_overdestroy_test::FreshUniverseDisabledForTest()) {
        std::vector<void*> natives;
        coop::pile_spawn_bind::CollectLiveTrashNatives(natives);
        for (void* a : natives) {
            if (coop::prop_element_tracker::IsBoundMirrorNative(a)) continue;
            // Any host-expressed mirror is the host's, save native or not (a mirror a convert or a carry
            // registered): the row walk never doomed a mirror row, and neither does this.
            if (const auto meid = coop::element::Registry::Get().EidForActor(a);
                meid != coop::element::kInvalidId) {
                const coop::element::Element* mel = coop::element::Registry::Get().Get(meid);
                if (mel && mel->IsMirror()) continue;
            }
            ++inClass;
            const std::wstring acls = R::ClassNameOf(a);
            if (Claimed(a)) { ++claimedCount; ++claimedByClass[acls]; continue; }
            if (Spared(a, acls, onHandAxis(a))) { ++sparedCount; continue; }
            if (coop::trash_native_hold::IsHeld(a)) { heldUnbound.push_back(a); continue; }
            if (ue_wrap::prop::IsGarbageClump(a)) ++unheldClumps;
            doomed.push_back(a);
            doomedClass.push_back(acls);
            ++doomedByClass[acls];
        }
    }
    // A row still in deadKeyedRows is a wire identity whose actor churn-died with no same-key
    // re-create. Under the join barrier wire expressions land only in a settled world, so this
    // should not happen; it is named per key so a log read localises it.
    for (const auto& [dkey, deid] : deadKeyedRows) {
        UE_LOGW("join_membership_sweep: dead keyed mirror row SURVIVED the re-bind pass -- eid=%u key='%s' "
                "has no churn re-create; this identity stays invisible here until the host re-expresses it "
                "(unexpected under the join barrier -- report)",
                static_cast<unsigned>(deid), dkey.c_str());
    }
    if (!keylessSkippedByClass.empty()) {
        size_t skippedTotal = 0;
        for (const auto& [k, v] : keylessSkippedByClass) skippedTotal += v;
        std::wstring topCls;
        int topCnt = 0;
        for (const auto& [k, v] : keylessSkippedByClass) {
            if (v > topCnt) { topCnt = v; topCls = k; }
        }
        UE_LOGW("join_membership_sweep: sweep SKIPPED %zu keyless unclaimed actor(s) across %zu class(es) "
                "(top: %d x '%ls') -- expected ~0 post-quiescence; a non-zero keyed-later count would "
                "mean the quiescence gate fired too early (regression tripwire)",
                skippedTotal, keylessSkippedByClass.size(), topCnt, topCls.c_str());
    }
    // The per-class completeness floor. The >50% valve is global, so a whole-class wipe slips under
    // it when the class is a minority of the world (every pile gone at 31% of all props). The floor
    // uses a positive signal, the host's independent GUObjectArray census (snapshot_census): a
    // doomed actor whose class the host reported more of than this bracket claimed is kept, since
    // the snapshot for that class is incomplete. Exact, not a percentage, so a legitimate clear
    // (host has 0, no census entry) still dooms. Applied before the valve, so the valve sees the
    // genuine remainder.
    if (coop::snapshot_census::HasCensus() && !doomed.empty() &&
        !coop::dev::force_overdestroy_test::FloorDisabledForTest()) {
        std::vector<void*> keptDoomed;
        std::vector<std::wstring> keptDoomedClass;
        keptDoomed.reserve(doomed.size());
        keptDoomedClass.reserve(doomed.size());
        std::unordered_map<std::wstring, int> floorKeptByClass;
        for (size_t i = 0; i < doomed.size(); ++i) {
            const std::wstring& c = doomedClass[i];
            const int hostHas = coop::snapshot_census::HostCountForClass(c);
            const auto cit = claimedByClass.find(c);
            const int claimedOfC = (cit == claimedByClass.end()) ? 0 : cit->second;
            // Not the drone's sack: no save carries it, each machine's own load makes one (drone_C::loadData), so a
            // sack the host named no copy of is this load's second one, not an expression the snapshot missed.
            if (hostHas > 0 && claimedOfC < hostHas && c != L"prop_dronesack_C") {
                ++floorKeptByClass[c];   // incomplete snapshot for class c -> KEEP, do not doom
                continue;
            }
            keptDoomed.push_back(doomed[i]);
            keptDoomedClass.push_back(c);
        }
        if (keptDoomed.size() != doomed.size()) {
            doomedByClass.clear();   // rebuild the histogram from the surviving doomed set
            for (const auto& c : keptDoomedClass) ++doomedByClass[c];
            size_t keptTotal = 0;
            std::wstring topCls;
            int topCnt = 0;
            for (const auto& [c, v] : floorKeptByClass) {
                keptTotal += static_cast<size_t>(v);
                if (v > topCnt) { topCnt = v; topCls = c; }
                const int hostHas = coop::snapshot_census::HostCountForClass(c);
                const auto cit = claimedByClass.find(c);
                const int claimedOfC = (cit == claimedByClass.end()) ? 0 : cit->second;
                UE_LOGW("join_membership_sweep: completeness FLOOR kept %d unclaimed '%ls' -- host census %d, "
                        "claimed only %d this bracket (INCOMPLETE snapshot, NOT a divergence)",
                        v, c.c_str(), hostHas, claimedOfC);
            }
            // Which host expressions the floor is waiting on: the keyless mirror rows that hold no live actor here.
            // Read-only, cold (once per join, only when the floor kept something).
            {
                std::vector<coop::element::Prop*> rows;
                coop::element::PropMirrors().Snapshot(rows);
                int unbound = 0;
                char firstEids[96] = "";
                size_t used = 0;
                for (coop::element::Prop* p : rows) {
                    if (!p || !p->IsMirror() || !p->GetName().empty()) continue;
                    void* ra = p->GetActor();
                    if (ra && p->HoldsLive(ra)) continue;
                    if (++unbound <= 6 && used + 12 < sizeof(firstEids))
                        used += static_cast<size_t>(std::snprintf(firstEids + used, sizeof(firstEids) - used, " %u",
                                                                  static_cast<unsigned>(p->GetId())));
                }
                UE_LOGI("join_membership_sweep: %d keyless host row(s) hold no live actor on this client (first eids:%s)",
                        unbound, firstEids);
            }
            UE_LOGW("join_membership_sweep: completeness floor KEPT %zu of %zu doomed actor(s) across %zu class(es) "
                    "(top: %d x '%ls') -- the host under-expressed these classes; the unclaimed locals SURVIVE",
                    keptTotal, doomed.size(), floorKeptByClass.size(), topCnt, topCls.c_str());
            doomed.swap(keptDoomed);
            doomedClass.swap(keptDoomedClass);
        }
    }

    // A diagnostic, not a filter: the load catch classifies by the class index, which can trail a world
    // load, so a clump it missed ran free. The count changes nothing here.
    if (unheldClumps > 0)
        UE_LOGW("trash_native_hold: %d unbound clump(s) were never held -- the load catch missed them", unheldClumps);

    // The held natives rejoin the doomed after the floor, which would otherwise keep them on a class
    // count; the valve below still sees them, so a partial bracket wipes nothing.
    for (void* a : heldUnbound) {
        std::wstring c = R::ClassNameOf(a);
        ++doomedByClass[c];
        doomed.push_back(a);
        doomedClass.push_back(std::move(c));
    }

    // The valve: the client loaded the host's save, so a legitimate divergence is a small delta. A
    // sweep that would destroy more than half the universe is an incomplete snapshot (the host
    // re-seeded mid-connect and sent a tiny first bracket, racing the chunked drain), and
    // destroying on it wipes the just-loaded world. Abort instead: the claimed stay converged, the
    // unclaimed survive until a fuller bracket re-expresses them, and the host's PropDestroy stream
    // still removes real deletions.
    if (inClass > 0 && static_cast<int>(doomed.size()) * 2 > inClass) {
        UE_LOGW("join_membership_sweep: claim sweep ABORTED -- would destroy %zu of %d in-universe "
                "actor(s) (>50%%); the host snapshot is INCOMPLETE (partial/racing bracket), not a "
                "divergence. Keeping the loaded world (%d claimed stay converged).",
                doomed.size(), inClass, claimedCount);
        // The identity reconcile already ran at the fire edge, before this sweep. The deferred
        // queues survive the bracket; only the spawn-time index resets.
        g_claimedActors.clear();
        g_selfAuthored.clear();   // the world is adjudicated (here: left alone); nothing left to spare
        g_claimTrackingActive = false;
        coop::pile_spawn_bind::Reset();
        coop::dev::pile_orphan_drill::NoteSweepDone(/*aborted=*/true);  // [dev] the orphans survive an aborted sweep
        coop::dev::pile_twin_drill::NoteSweepDone();     // [dev] the twin drill starts its cleaning
        return;
    }

    // The destroys, with OnDestroy-parity teardown and echo-suppressed so the K2_DestroyActor
    // observer does not broadcast them; deferred=false, since this runs from the event_feed drain,
    // not inside a BP graph.
    for (void* a : doomed) {
        // One line per doomed actor with its class, key and position; the histogram below says what
        // died, this says which and where. Cold path, once per join.
        {
            const std::wstring dk = ue_wrap::prop::GetInteractableKeyString(a);
            ue_wrap::FVector dl{};
            const bool dlRead = ue_wrap::engine::TryGetActorLocation(a, dl);
            UE_LOGI("join_membership_sweep:   dooming '%ls' key='%ls' loc=(%.1f,%.1f,%.1f)%s",
                    R::ClassNameOf(a).c_str(), dk.c_str(), dl.X, dl.Y, dl.Z, dlRead ? "" : " (unread)");
        }
        if (coop::trash_native_hold::IsHeld(a)) coop::trash_native_hold::NoteRetired(a);
        coop::remote_prop::ClearAnyDriveFor(a);
        ue_wrap::engine::ReleaseMainPlayerGrabIfHolding(localPlayer, a);
        coop::prop_lifecycle::DestroyLocalProp(a, /*deferred=*/false);
    }
    UE_LOGI("join_membership_sweep: claim sweep -- %d in-universe actors live, "
            "%d claimed (expressed on the wire this bracket), %d spared (the hand axis, the player's own, "
            "per-player state), %d unclaimed locals destroyed (client adopts host world)",
            inClass, claimedCount, sparedCount, static_cast<int>(doomed.size()));
    coop::dev::pile_orphan_drill::NoteSweepDone(/*aborted=*/false);  // [dev] the orphan drill's verdict (a latched bool read when off)
    coop::dev::pile_twin_drill::NoteSweepDone();     // [dev] the twin drill starts its cleaning
    if (!heldUnbound.empty())
        UE_LOGI("join_membership_sweep:   %zu of them held natives the host never bound (past the completeness floor)",
                heldUnbound.size());
    // The doomed-class histogram: a wrongly-universed class shows up here, not as a delayed crash.
    {
        std::vector<std::pair<std::wstring, int>> hist(doomedByClass.begin(), doomedByClass.end());
        std::sort(hist.begin(), hist.end(),
                  [](const auto& l, const auto& r) { return l.second > r.second; });
        int shown = 0;
        for (const auto& [hcls, cnt] : hist) {
            if (++shown > 10) {
                UE_LOGI("join_membership_sweep:   doomed ... +%zu more classes",
                        hist.size() - 10);
                break;
            }
            UE_LOGI("join_membership_sweep:   doomed %d x '%ls'", cnt, hcls.c_str());
        }
    }

    // The orphan census, read-only: the native level chipPiles no arriving expression bound within 1
    // cm. The bracket is drained before the sweep fires (Begin, every PropSpawn and Complete are
    // FIFO on one lane; Complete only arms), so a leftover is real host drift: the host moved or
    // collected the pile since the save the client loaded. The trash walk above dooms the ones the
    // floor lets go, so this reports what survived it, and a player can grab one through the real
    // interaction system with no GrabIntent sent. Each orphan is banded by its distance to the
    // nearest bound pile, so a removal threshold comes from measured drift. This diverges from
    // MTA, which removes only by id (Packet_EntityRemove): a chipPile is keyless and level-placed,
    // so position is the only key. The summary prints at zero orphans too, or a clean join looks
    // like a census that never ran. LogCensus re-enumerates with fresh indices: a mass purge runs
    // right at the sweep and churns the GUObjectArray, so stored indices false-negative on every
    // survivor. One array walk per join.
    coop::pile_spawn_bind::LogCensus();
    // The kerfur off-to-active retire is RunReconcile's step 3; when no bracket armed (a lost
    // SnapshotBegin) quiescence_drain::OnTick covers it every client tick.

    g_claimedActors.clear();
    g_selfAuthored.clear();   // the sweep has adjudicated; a later bracket re-decides from the host's snapshot
    g_claimTrackingActive = false;
    coop::pile_spawn_bind::Reset();  // the candidate pointers would dangle past the GC below; the deferred reconcile queues survive
    // The engine's own purge follows the mass destroy, as after a level transition: otherwise the
    // pending-kill actors and the bracket's transients sit until the periodic purge, a client RSS
    // plateau over 10 GB that grazed the process commit cap. Under the join cover, the hitch is
    // invisible.
    if (!ue_wrap::engine::ForceGarbageCollection()) {
        UE_LOGW("join_membership_sweep: post-sweep CollectGarbage unresolved -- relying on the engine's periodic purge");
    }
}

void ArmDivergenceSweep() {
    if (!g_claimTrackingActive) {
        // A SnapshotComplete without its Begin does not arm a sweep with no claim set behind it.
        UE_LOGW("join_membership_sweep: divergence sweep arm requested but tracking not armed -- skipping");
        return;
    }
    // The sweep is deferred; claim tracking stays armed so a host PropSpawn or a client
    // self-announce during the quiesce window still claims its actor. A re-arm happens only on a
    // genuine world transition, and the membership bound plus the valve keep that re-fire safe.
    g_sweepPending = true;
    g_sweepFired = false;
    g_sweepArmedAt = std::chrono::steady_clock::now();
    // A fresh probe session: with the join barrier the world was settled at the announce, so this
    // normally latches after the minimum stability window (about 2 s); it exists for a load tail
    // resuming between the announce and SnapshotComplete (a late straggler wave, a purge under the
    // bracket). The probe owns stability, purge awareness and the ceiling.
    coop::world_load_episode::ArmQuiesceProbe("post-snapshot sweep gate");
    UE_LOGI("join_membership_sweep: divergence sweep ARMED -- deferring to the load-tail "
            "quiescence latch (world_load_episode probe session)");
}

void TickClientReconcile() {
    // The steady-state identity reconcile runs every tick, self-gated (a quiescence bool, a
    // pending-work bool, a 250 ms debounce); it walks the array only when a save pile moved after a
    // twin was armed. Below it is the join one-shot, zero cost when disarmed.
    coop::element::quiescence_drain::OnTick();
    // The one probe owner, also driven from net_pump for the announce gate; double-driving is
    // throttled inside.
    const bool quiesced = coop::world_load_episode::TickQuiesceProbe();
    if (!g_sweepPending) {
        // The lost-bracket backstop (kBracketFlakeMs): quiescence declared without a doom sweep, no
        // claims exist on this path. Client only: the probe arms only on client paths.
        if (!g_sweepFired && !g_claimTrackingActive && quiesced &&
            coop::world_load_episode::MsSinceQuiesced() > kBracketFlakeMs) {
            g_sweepFired = true;
            UE_LOGW("join_membership_sweep: no snapshot bracket within %d s of the world-ready "
                    "announce (SnapshotBegin lost / host wedged?) -- declaring load-tail quiescence "
                    "WITHOUT a doom sweep so the deferred reconcile queues drain via the steady tick",
                    kBracketFlakeMs / 1000);
            // The flake also shortens the reconcile window to the bound the header promises.
            coop::world_load_episode::NoteBracketFlake();
            coop::dev::pile_orphan_drill::NoteNoSweep();  // [dev] the orphan drill's INVALID: no sweep to judge (a latched bool read when off)
            coop::dev::pile_twin_drill::NoteNoSweep();       // [dev] the twin drill's INVALID
        }
        return;  // zero cost when disarmed (the steady state)
    }
    UE_ASSERT_GAME_THREAD("join_membership_sweep::TickClientReconcile");  // no-mutex: all sweep state is GT-only
    // A ceiling latch arrives here like a stable one (degraded, and logged loud by the probe).
    if (!quiesced) return;

    // The local player is re-resolved here (a pointer stashed at arm time could go stale); the
    // sweep releases its grab if a doomed actor is held. The registry's, which is never a puppet.
    void* localPlayer = coop::players::Registry::Get().Local();
    const auto msSinceArm = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now() - g_sweepArmedAt).count();
    UE_LOGI("join_membership_sweep: divergence sweep FIRING (probe latched; %lldms after arm)",
            static_cast<long long>(msSinceArm));
    g_sweepPending = false;
    g_sweepFired = true;  // load tail drained -> npc_adoption may now fresh-spawn no-twin save NPCs
    coop::save_identity_bind::ForceSaveChurnForTest();  // dev: a synthetic unbind so the re-bind lane runs with N > 0
    // The deferred reconcile runs before the doom adjudication with claim tracking still armed, so
    // a reconcile that converge-binds a re-create claims it and the sweep spares it. Doom judges
    // last.
    coop::element::quiescence_drain::RunReconcile();
    // A world gets one save replay, before its announce, and a keyed prop re-created after the
    // registry seeded (a world swap, or GC churn) reuses a freed GUObjectArray slot: NumObjects stays
    // flat and the steady re-seed's grew-gate never indexes it, so it is invisible to the membership
    // here and survives as a duplicate (the joining client's starting suitcase, twice). The
    // tracked-key membership is refreshed at this one cold per-join point, so the re-create is either
    // re-bind-spared or doomed, leaving exactly one. One array walk per join.
    coop::prop_element_tracker::ReSeedKnownKeyedProps(nullptr);
    RunDivergenceSweep_(localPlayer);
    // The read-only probes and the bind summary report at quiescence.
    coop::dev::spawn_order_probe::EmitVerdictAtQuiescence();
    coop::dev::join_window_pos_trace::EmitVerdictAtQuiescence();
    coop::save_identity_bind::EmitBindSummary();
    // The sweep just destroyed the join-window ghosts and duplicates, so every still-hidden
    // survivor is revealed and the deferred-hide window closes; the destroyed are liveness-skipped
    // inside mirror_defer.
    coop::mirror_defer::RevealAllSurvivorsAtQuiescence();
}

bool IsInDivergenceUniverseUnclaimed(void* actor) {
    // The universe membership test without the armed precondition: an unclaimed, in-universe keyed
    // Aprop the host has not expressed. Shared by IsPendingSweepCandidate and the pre-quiescence
    // grab guard in trash_collect_sync, so there is one definition of the lineage.
    if (!actor) return false;
    if (Claimed(actor)) return false;  // host-expressed / self-claimed legit drop -> not a ghost
    void* cls = R::ClassOf(actor);
    if (!ue_wrap::prop::IsClassKeyedInteractable(cls)) return false;  // out of the divergence universe
    if (!R::IsLive(actor)) return false;
    if (ue_wrap::prop::IsChipPile(actor)) return false;  // pile has its own collect/share + grab-hook destroy path
    if (Spared(actor, R::ClassNameOf(actor), coop::hand_item::IsHandAxisActor(actor))) return false;
    // A kerfur prop mirror is host-driven state (its host-range eid is bound when the convert or
    // adoption materialises it), never a save-loaded local: exempt, like the chipPile and the
    // per-player classes. The sweep itself never sees a mirror; this serves the grab guard, which
    // is handed an arbitrary actor.
    if (coop::kerfur_entity::GetKerfurMirrorEidForActor(actor) != coop::element::kInvalidId) return false;
    return true;  // unclaimed in-universe keyed Aprop = a divergence candidate awaiting adjudication
}

bool IsPendingSweepCandidate(void* actor) {
    // A sweep is armed and this actor is one of its candidates.
    return g_sweepPending && IsInDivergenceUniverseUnclaimed(actor);
}

bool HasLoadTailQuiesced() { return g_sweepFired; }

void OnClientWorldReadyResetSweep() {
    if (g_sweepPending)
        UE_LOGI("join_membership_sweep: client world-ready -- cancelling a pending divergence sweep "
                "from the prior world (the new snapshot bracket will re-arm it)");
    g_sweepPending = false;
    g_sweepFired = false;
}

void ResetClaimTracking() {
    if (g_claimTrackingActive) {
        UE_LOGI("join_membership_sweep: claim tracking reset mid-snapshot (disconnect) -- "
                "%zu claims dropped, no sweep", g_claimedActors.size());
    }
    g_claimedActors.clear();
    g_selfAuthored.clear();
    g_claimTrackingActive = false;
    // A mid-snapshot drop also cancels a deferred sweep, or the tick driver would fire it against a
    // torn-down world.
    g_sweepPending = false;
    g_sweepFired = false;
    coop::pile_spawn_bind::Reset();  // session teardown: drop the spawn-time index (dangling-pointer hygiene)
    coop::element::quiescence_drain::Reset();  // session teardown: drop the deferred reconcile queues (the ONLY site that clears them)
    coop::kerfur_reconcile::Reset();  // scope A: drop any unconsumed save-time kerfur retire across sessions
    coop::mirror_defer::Reset();  // instant-world: reveal any still-hidden mirror + disarm the deferred-hide window
    coop::world_load_episode::Reset();  // clear the world-load episode across sessions
}

// OnSpawn gates the level-pile twin destroy on an open bracket.
bool IsClaimTrackingActive() { return g_claimTrackingActive; }

// OnSpawn hands the claim set to pile_spawn_bind's twin destroy and adopt, so a claimed native is
// skipped.
const std::unordered_map<void*, ue_wrap::reflection::SlotId>& ClaimedActors() { return g_claimedActors; }

}  // namespace coop::join_membership_sweep

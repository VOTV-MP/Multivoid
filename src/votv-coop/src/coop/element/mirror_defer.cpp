// coop/element/mirror_defer.cpp -- see coop/element/mirror_defer.h. Instant-world deferred-spawn
// visibility.

#include "coop/element/mirror_defer.h"

#include "coop/dev/show_red.h"              // [dev] the creature shows drill's red arm

#include "ue_wrap/engine/engine.h"          // SetActorHiddenInGame + SetActorEnableCollision
#include "ue_wrap/engine/engine_attach.h"   // a mirror's primitives: OwnPrimitiveComponents, Get/SetComponentCollisionEnabled
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"  // UE_ASSERT_GAME_THREAD
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"      // InternalIndexOf + IsLiveByIndex

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace coop::mirror_defer {
namespace {

namespace R = ue_wrap::reflection;

// One hidden host mirror. `idx` is the captured InternalIndex so reveal-time liveness is the
// GC-robust IsLiveByIndex (the raw actor ptr can be freed by a sweep that destroys a ghost
// between hide and reveal -- never deref it first). `collision` records what the hide did to
// collision (so reveal restores exactly that); for PhysicsOnly `comps` holds each primitive the hide
// changed, with the GetCollisionEnabled it found, and `primitives` counts the actor's own primitives the
// hide walked. `fallbackWhy` is why a PhysicsOnly hide became Off (null when it did not). `hold` = held
// to quiescence.
struct CompRec { ue_wrap::CachedObjRef comp; int prev; };
struct HiddenRec {
    void* actor; int32_t idx; HideCollision collision; std::vector<CompRec> comps; int primitives;
    const char* fallbackWhy; bool hold;
};

// eid -> hidden record. This IS the authoritative hidden set: a mirror is hidden ONLY via
// OnMirrorSpawned, which records here, so walking this map at quiescence reveals everything we
// hid and nothing can be left stuck hidden -- by construction, not by a sweep that looks for
// strays. Game-thread only (no mutex).
std::unordered_map<uint32_t, HiddenRec> g_hidden;
// eids already revealed this join -- OnMirrorSpawned must NEVER re-hide one. A trash spawn is
// idempotent for the same eid, so a post-lift re-spawn convergence of an already-revealed
// confirmed mirror would otherwise vanish it until quiescence. The rule
// is: do not re-hide on the idempotent re-spawn return, for any mirror kind.
std::unordered_set<uint32_t> g_revealed;
// eids the host itself hides (SetHostHidden), and whether the host's collision is on where it said (SetHostSolid). Kept
// across Arm and Reset: a re-bracketed world keeps its copies.
std::unordered_set<uint32_t> g_hostHidden;
std::unordered_map<uint32_t, bool> g_hostSolid;
bool g_armed = false;
// The dev hold of the lift and the quiescence reveal (SetLiftHold), and which of the two waits on it.
LiftHold g_liftHold = nullptr;
bool g_liftWaiting = false;
bool g_quiescenceWaiting = false;

// The reveal listeners, game thread only.
// Unbounded, as the object index keeps its listeners (Source's entity list, entitylist.h:82): a fixed table refuses its
// next consumer at boot.
std::vector<void (*)(uint32_t)> g_revealListeners;

// Tells every listener, once per eid, that the eids were revealed. Called after the caller's erase or clear.
void NotifyRevealed(const std::vector<uint32_t>& eids) {
    for (const uint32_t eid : eids)
        for (size_t i = 0; i < g_revealListeners.size(); ++i) g_revealListeners[i](eid);
}

// Reveal one record: Show + restore what the hide changed of collision (Off: the actor flag back on;
// PhysicsOnly: each primitive's value the hide found, for those still live). Liveness-gated -- a record
// whose actor was destroyed by the quiescence sweep (a ghost) is simply dropped, never touched.
void RevealRec(uint32_t eid, const HiddenRec& r) {
    if (!R::IsLiveByIndex(r.actor, r.idx)) return;  // swept ghost / GC'd -> nothing to reveal
    if (!g_hostHidden.count(eid) || coop::dev::show_red::RevealsHidden())  // [dev] red reveal
        ue_wrap::engine::SetActorHiddenInGame(r.actor, false);
    switch (r.collision) {
    case HideCollision::Keep:
        break;
    case HideCollision::Off: {
        const auto solid = g_hostSolid.find(eid);
        ue_wrap::engine::SetActorEnableCollision(r.actor, coop::dev::show_red::RevealsSolid() ||  // [dev] red
                                                              solid == g_hostSolid.end() || solid->second);
        break;
    }
    case HideCollision::PhysicsOnly:
        for (const CompRec& c : r.comps)
            if (void* comp = c.comp.Get()) ue_wrap::engine::SetComponentCollisionEnabled(comp, static_cast<uint8_t>(c.prev));
        break;
    }
}

// PhysicsOnly for all of an actor's own primitives, or nothing: every primitive is read first, and the hide
// changes none unless all read, the root has the physics facet and the walk was whole. A component with the
// physics bit (2, 3) becomes 2, a query-only one (1) becomes 0, one with none stays. `why` names the refusal
// (null on success); a write that fails is undone.
// The refusal for a root with no physics facet; the fallback line tells a root that does not simulate (expected)
// from one that does (a defect) by comparing against this one string.
constexpr const char kWhyNoPhysicsFacet[] = "the root has no physics facet";

// `walk` says which bound a refused walk reached (WalkBound::None for any other refusal).
bool HidePhysicsOnly(void* actor, std::vector<CompRec>& changed, int& primitives, const char*& why,
                     ue_wrap::engine::OwnWalkStop& walk) {
    std::vector<void*> comps;
    const int n = ue_wrap::engine::OwnPrimitiveComponents(actor, comps, walk);
    primitives = n > 0 ? n : 0;
    if (n < 0) {
        switch (walk.bound) {
        case ue_wrap::engine::WalkBound::ComponentsVisited:      why = "the walk's bound of components visited"; break;
        case ue_wrap::engine::WalkBound::ChildrenPerComponent:   why = "the walk's bound of children per component"; break;
        case ue_wrap::engine::WalkBound::PendingStack:           why = "the walk's bound of pending components"; break;
        case ue_wrap::engine::WalkBound::None:                   why = "the walk refused without naming a bound"; break;
        }
        return false;
    }
    if (n == 0) { why = "the root is not a primitive"; return false; }
    std::vector<int> prev(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        prev[i] = ue_wrap::engine::GetComponentCollisionEnabled(comps[i]);
        if (prev[i] < 0) { why = "a primitive's collision did not read"; return false; }
    }
    if ((prev[0] & 2) == 0) { why = kWhyNoPhysicsFacet; return false; }
    for (int i = 0; i < n; ++i) {
        const int target = (prev[i] & 2) ? 2 : 0;
        if (target == prev[i]) continue;
        CompRec rec;
        rec.comp.Set(comps[i]);
        rec.prev = prev[i];
        if (!ue_wrap::engine::SetComponentCollisionEnabled(comps[i], static_cast<uint8_t>(target))) {
            for (const CompRec& c : changed)
                if (void* comp = c.comp.Get()) ue_wrap::engine::SetComponentCollisionEnabled(comp, static_cast<uint8_t>(c.prev));
            changed.clear();
            why = "a primitive's collision did not write";
            return false;
        }
        changed.push_back(rec);
    }
    return true;
}

}  // namespace

void SetHostHidden(uint32_t eid, void* actor, bool hidden) {
    UE_ASSERT_GAME_THREAD("mirror_defer::SetHostHidden");
    if (!actor) return;
    if (hidden)
        g_hostHidden.insert(eid);
    else
        g_hostHidden.erase(eid);
    if (!g_hidden.count(eid)) ue_wrap::engine::SetActorHiddenInGame(actor, hidden);
}

void SetHostSolid(uint32_t eid, void* actor, bool solid) {
    UE_ASSERT_GAME_THREAD("mirror_defer::SetHostSolid");
    if (!actor) return;
    g_hostSolid[eid] = solid;
    const auto hidden = g_hidden.find(eid);
    if (hidden != g_hidden.end() && hidden->second.collision == HideCollision::Off) return;  // the reveal gives it
    ue_wrap::engine::SetActorEnableCollision(actor, solid);
}

void ForgetHostWords(uint32_t eid) {
    if (!g_hostHidden.empty()) g_hostHidden.erase(eid);
    if (!g_hostSolid.empty()) g_hostSolid.erase(eid);
}

void ForgetAllHostWords() {
    g_hostHidden.clear();
    g_hostSolid.clear();
}

bool OnReveal(void (*fn)(uint32_t eid)) {
    UE_ASSERT_GAME_THREAD("mirror_defer::OnReveal");
    if (!fn) return false;
    for (size_t i = 0; i < g_revealListeners.size(); ++i)
        if (g_revealListeners[i] == fn) return true;
    g_revealListeners.push_back(fn);
    return true;
}

void Arm() {
    UE_ASSERT_GAME_THREAD("mirror_defer::Arm");
    // Reveal any stale hidden mirrors from a PRIOR bracket before re-arming (a soft re-bracket -- two
    // SnapshotBegin without a disconnect in between -- would otherwise strand them invisible). Liveness-gated,
    // so a full teardown's dead actors are a harmless no-op. Same reveal-then-clear discipline as Reset().
    std::vector<uint32_t> revealed;
    revealed.reserve(g_hidden.size());
    for (auto& kv : g_hidden) { RevealRec(kv.first, kv.second); revealed.push_back(kv.first); }
    g_armed = true;
    g_liftWaiting = g_quiescenceWaiting = false;
    g_hidden.clear();
    g_revealed.clear();
    NotifyRevealed(revealed);
    UE_LOGI("mirror_defer: ARMED -- join deferred-hide window open (new host mirrors spawn hidden "
            "until lift/quiescence reveal; reconcile backup untouched)");
}

void Reset() {
    // Abort / mid-drain re-bracket / teardown. REVEAL everything still alive FIRST so a hidden mirror is
    // never stranded invisible (on a soft re-bracket the world persists; on a full teardown the actors are
    // dead -> liveness-gated reveal is a harmless no-op), then drop all tracking + disarm.
    std::vector<uint32_t> revealed;
    revealed.reserve(g_hidden.size());
    for (auto& kv : g_hidden) { RevealRec(kv.first, kv.second); revealed.push_back(kv.first); }
    g_armed = false;
    g_liftWaiting = g_quiescenceWaiting = false;
    g_hidden.clear();
    g_revealed.clear();
    NotifyRevealed(revealed);
}

void OnMirrorSpawned(uint32_t eid, void* actor, HideCollision collision, bool holdUntilQuiescence) {
    UE_ASSERT_GAME_THREAD("mirror_defer::OnMirrorSpawned");
    if (!g_armed || !actor || eid == 0u) return;
    if (g_revealed.count(eid)) return;  // already shown this join -> never re-hide (idempotent re-spawn)
    const int32_t idx = R::InternalIndexOf(actor);
    const auto prior = g_hidden.find(eid);
    if (prior != g_hidden.end()) {
        // The same actor again: the first record stands (it holds what the mirror had before any hide). A
        // different actor under this eid: the old one is shown and restored before the new one is hidden.
        if (prior->second.actor == actor && prior->second.idx == idx) return;
        RevealRec(eid, prior->second);
        g_hidden.erase(prior);
    }
    ue_wrap::engine::SetActorHiddenInGame(actor, true);
    std::vector<CompRec> comps;
    int primitives = 0;
    const char* fallbackWhy = nullptr;
    ue_wrap::engine::OwnWalkStop walk;
    if (collision == HideCollision::PhysicsOnly && !HidePhysicsOnly(actor, comps, primitives, fallbackWhy, walk)) {
        // The actor-level Off, today's hide: nothing of PhysicsOnly was applied, and the reveal restores the flag.
        const std::wstring cls = R::ClassNameOf(actor);
        if (walk.bound != ue_wrap::engine::WalkBound::None) {
            UE_LOGW("mirror_defer: eid=%u (%ls) fell back to Off: %s (bound %d); the walk visited %d components, "
                    "%d primitives found, the largest child count %d",
                    eid, cls.c_str(), fallbackWhy, walk.limit, walk.visited, walk.primitives, walk.largestChildren);
        } else if (fallbackWhy == kWhyNoPhysicsFacet && !ue_wrap::engine::IsActorRootSimulatingPhysics(actor)) {
            // A root that does not simulate has no floor to keep: the hide without collision is what it is meant to get.
            UE_LOGI("mirror_defer: eid=%u (%ls) has no simulated root: hidden without collision until revealed",
                    eid, cls.c_str());
        } else {
            UE_LOGW("mirror_defer: eid=%u (%ls) fell back to Off: %s (%d primitives walked)", eid, cls.c_str(), fallbackWhy,
                    primitives);
        }
        collision = HideCollision::Off;
    }
    if (collision == HideCollision::Off) ue_wrap::engine::SetActorEnableCollision(actor, false);
    g_hidden[eid] = HiddenRec{actor, idx, collision, std::move(comps), primitives, fallbackWhy, holdUntilQuiescence};
}

bool HideInfoOf(uint32_t eid, HideInfo& out) {
    const auto it = g_hidden.find(eid);
    if (it == g_hidden.end()) return false;
    out = HideInfo{it->second.collision, it->second.primitives, it->second.fallbackWhy};
    return true;
}

void RevealConfirmedAtLift() {
    UE_ASSERT_GAME_THREAD("mirror_defer::RevealConfirmedAtLift");
    if (!g_armed) return;
    if (g_liftHold && g_liftHold()) {
        g_liftWaiting = true;
        UE_LOGI("mirror_defer: lift-reveal WAITS on the dev hold (%zu hidden mirror(s))", g_hidden.size());
        return;
    }
    std::vector<uint32_t> revealed;
    for (auto it = g_hidden.begin(); it != g_hidden.end();) {
        if (it->second.hold) { ++it; continue; }  // local twin still visible -> wait for quiescence
        RevealRec(it->first, it->second);
        g_revealed.insert(it->first);
        revealed.push_back(it->first);
        it = g_hidden.erase(it);
    }
    UE_LOGI("mirror_defer: lift-reveal -- %zu confirmed mirror(s) shown, %zu held to quiescence "
            "(the assembled world is now visible; the uncertain tail stays hidden)",
            revealed.size(), g_hidden.size());
    NotifyRevealed(revealed);
}

void RevealAllSurvivorsAtQuiescence() {
    UE_ASSERT_GAME_THREAD("mirror_defer::RevealAllSurvivorsAtQuiescence");
    if (!g_armed) return;
    if (g_liftHold && g_liftHold()) {
        g_quiescenceWaiting = true;
        UE_LOGI("mirror_defer: quiescence-reveal WAITS on the dev hold (%zu hidden mirror(s))", g_hidden.size());
        return;
    }
    std::vector<uint32_t> revealed;
    revealed.reserve(g_hidden.size());
    for (auto& kv : g_hidden) { RevealRec(kv.first, kv.second); revealed.push_back(kv.first); }
    g_hidden.clear();
    g_armed = false;
    UE_LOGI("mirror_defer: quiescence-reveal -- %zu held/tail mirror(s) shown; deferred-hide window "
            "CLOSED (steady-state spawns now visible immediately)", revealed.size());
    NotifyRevealed(revealed);
}

void SetLiftHold(LiftHold held) {
    UE_ASSERT_GAME_THREAD("mirror_defer::SetLiftHold");
    g_liftHold = held;
}

void ResumeHeldLift() {
    UE_ASSERT_GAME_THREAD("mirror_defer::ResumeHeldLift");
    if (!g_liftHold || g_liftHold()) return;
    const bool lift = g_liftWaiting, quiescence = g_quiescenceWaiting;
    g_liftWaiting = g_quiescenceWaiting = false;
    if (lift) {
        UE_LOGI("mirror_defer: the dev hold ended -- the waiting lift-reveal runs now");
        RevealConfirmedAtLift();
    }
    if (quiescence) {
        UE_LOGI("mirror_defer: the dev hold ended -- the waiting quiescence-reveal runs now");
        RevealAllSurvivorsAtQuiescence();
    }
}

}  // namespace coop::mirror_defer

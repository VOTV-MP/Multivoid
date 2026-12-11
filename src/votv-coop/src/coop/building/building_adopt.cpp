// coop/building/building_adopt.cpp -- see coop/building/building_adopt.h.

#include "coop/building/building_adopt.h"

#include "coop/building/building_enrol.h"  // WalkLivePieces, WireableKey
#include "coop/building/building_join.h"  // DestroyPiece
#include "coop/building/building_lifecycle.h"  // Tick
#include "coop/building/building_nail.h"  // OnAdopted
#include "coop/building/building_state.h"  // SameClassName
#include "coop/dev/building_join_drill.h"
#include "coop/dev/building_state_drill.h"
#include "coop/element/bind_wait.h"
#include "coop/element/building.h"
#include "coop/element/identity_create.h"  // CreateOrAdoptBuildingMirror
#include "coop/element/mirror_managers.h"  // BuildingMirrors
#include "coop/element/registry.h"
#include "coop/props/join_membership_sweep.h"  // HasLoadTailQuiesced
#include "coop/props/prop_key_index.h"
#include "ue_wrap/actors/prop.h"  // GetInteractableKeyString
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"  // TryGetActorLocation
#include "ue_wrap/engine/world_identity.h"

#include <cstdint>
#include <limits>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace coop::building_adopt {
namespace {

namespace R   = ue_wrap::reflection;
namespace KI  = coop::prop_key_index;
namespace BJD = coop::dev::building_join_drill;
namespace BSD = coop::dev::building_state_drill;

// One piece the host named (or one it says is gone), and the key it is being looked for by.
struct Entry {
    uint32_t     eid;
    std::wstring key;
    std::wstring orig;
    std::wstring cls;
    ue_wrap::FVector at;  // where the host's piece stands (a gone: where the lost copy stood)
    bool         byOrig;  // asked by `orig`: `key` read no copy here
    bool         gone;    // the host's `gone` for `key`: a copy found is destroyed, not bound
    bool         onWatch = false;  // a gone that found its copy and waits for the nail watch to settle
};

enum class Outcome : uint8_t { Done, Pending, WatchWait, Absent, Refused };

std::vector<Entry> g_pending;   // the key index could not answer yet, or the nail watch has not settled
std::vector<Entry> g_origPass;  // `key` read no copy: asked by `orig` at the end op
bool     g_endSeen = false;     // the replay's end op arrived
bool     g_settledSaid = false;
void (*g_onSettled)() = nullptr;  // OnReplaySettled: the lane that spawns the pieces no copy answered for
// How each piece the host named came out, by its element id (Resolution). Cleared with each new replay and by Reset.
std::unordered_map<uint32_t, Resolution> g_resolution;
uint64_t g_triedVersion = 0;    // the index's table, as it stood when the pending were last asked
bool     g_triedWatch = false;  // whether the nail watch had settled when they were last asked

// The tally of the replay in progress.
struct Tally {
    int adopted = 0, byOrig = 0, lacking = 0, refused = 0, unresolved = 0, deleted = 0, goneAbsent = 0;
};
Tally g_tally;
constexpr int kNamedLacking = 20;  // the first few absent pieces are named; the rest are counted

std::string Narrow(const std::wstring& w) {
    std::string s;
    s.reserve(w.size());
    for (wchar_t c : w) s.push_back(static_cast<char>(c & 0xFF));
    return s;
}

// A new replay begins at the first op after the last one settled.
void BeginReplayIfNew() {
    if (!g_settledSaid) return;
    g_endSeen = false;
    g_settledSaid = false;
    g_tally = Tally{};
    g_resolution.clear();
}

void Record(const Entry& e, Resolution r) {
    if (!e.gone) g_resolution[e.eid] = r;
}

// Bind `actor`, found by `e`'s key, to the host's id. One id per actor, and the copy is never replaced.
Outcome Bind(const Entry& e, void* actor) {
    if (!coop::building_state::SameClassName(R::ClassNameOf(actor), e.cls.c_str())) {
        UE_LOGW("building_adopt: eid=%u key='%ls' names a '%ls' here, not the host's '%ls' -- not bound", e.eid,
                (e.byOrig ? e.orig : e.key).c_str(), R::ClassNameOf(actor).c_str(), e.cls.c_str());
        return Outcome::Refused;
    }
    const coop::element::ElementId held = coop::element::Registry::Get().EidForActor(actor);
    if (held != coop::element::kInvalidId && held != e.eid) {
        UE_LOGW("building_adopt: eid=%u would bind an actor that already holds eid=%u (key='%ls') -- refused", e.eid,
                held, (e.byOrig ? e.orig : e.key).c_str());
        return Outcome::Refused;
    }
    if (!coop::element::CreateOrAdoptBuildingMirror(e.eid, actor, e.key, e.cls, /*senderSlot=*/0)) {
        UE_LOGW("building_adopt: eid=%u is bound to another actor here -- key='%ls' not bound", e.eid, e.key.c_str());
        return Outcome::Refused;
    }
    if (e.orig != e.key)
        if (auto* row = coop::element::BuildingMirrors().Get(e.eid)) row->SetOrigKey(Narrow(e.orig));
    coop::element::bind_wait::OnBound(e.eid);  // what waited for this piece's bind (a nail's end) replays at the next Pump
    coop::building_nail::OnAdopted(actor);  // a joiner's own nail between two props holds no constraint
    return Outcome::Done;
}

// The host lost this piece since the joiner's capture: the copy goes, the nail's drop with it suppressed. A nail waits for
// the watch that suppresses the drop, and is left standing when that watch is dead.
Outcome Delete(const Entry& e, void* actor) {
    switch (coop::building_join::DestroyPiece(actor)) {
    case coop::building_join::Destroy::Done:
        UE_LOGI("building_adopt: key='%ls' is gone on the host -- the copy here is destroyed", e.key.c_str());
        return Outcome::Done;
    case coop::building_join::Destroy::WaitsOnWatch:
        return Outcome::WatchWait;
    case coop::building_join::Destroy::WatchDead:
        UE_LOGW("building_adopt: the host's gone for key='%ls' is not applied: the watch that suppresses a nail's drop is dead, "
                "so the copy here stands", e.key.c_str());
        return Outcome::Refused;
    case coop::building_join::Destroy::Failed:
        break;
    }
    UE_LOGW("building_adopt: the host's gone for key='%ls' did not destroy the copy here", e.key.c_str());
    return Outcome::Refused;
}

// ---- the copies that carry one key ----
//
// The key index names one holder of a key, the lowest slot's. Two copies can share a baked key, and a key is not an
// identity, so a key the index answers for is read again from the world: every live piece, by the key it carries. The table
// is built once for a state of the index (its version and the world) and not per op.
struct Copies {
    uint64_t version = 0;
    uint32_t generation = 0;
    bool     built = false;
    std::unordered_map<std::wstring, std::vector<ue_wrap::CachedObjRef>> byKey;  // slot-checked: the table outlives a tick
};
Copies g_copies;

void CollectCopy(void* ctx, void* actor, void*) {
    const std::wstring key = ue_wrap::prop::GetInteractableKeyString(actor);
    if (!coop::building_enrol::WireableKey(key)) return;
    ue_wrap::CachedObjRef ref;
    ref.Set(actor);
    (*static_cast<decltype(Copies::byKey)*>(ctx))[key].push_back(ref);
}

// The pieces carrying `key` as the table last read them, null when the world could not be walked or none does.
const std::vector<ue_wrap::CachedObjRef>* CopiesOf(const std::wstring& key) {
    const uint64_t v = KI::Version();
    const uint32_t g = ue_wrap::world_identity::Generation();
    if (!g_copies.built || g_copies.version != v || g_copies.generation != g) {
        g_copies.byKey.clear();
        g_copies.built = coop::building_enrol::WalkLivePieces(&CollectCopy, &g_copies.byKey);
        g_copies.version = KI::Version();  // after the walk, whose drain may have moved it
        g_copies.generation = ue_wrap::world_identity::Generation();  // after the walk, which refreshed the world
    }
    const auto it = g_copies.byKey.find(key);
    return g_copies.built && it != g_copies.byKey.end() ? &it->second : nullptr;
}

float Dist2(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return dx * dx + dy * dy + dz * dz;
}

// The copy that is `e`'s own among the live copies carrying `key`: one already bound to its id, else the nearest to where
// the host's piece stands of those bound to no id, so each copy is bound at most once. `indexed` is the index's answer, kept
// when the world read finds nothing; null when every copy is bound to another piece. A `gone` names no class, so any copy of
// the key counts for it.
void* OwnCopy(const Entry& e, const std::wstring& key, void* indexed) {
    const std::vector<ue_wrap::CachedObjRef>* copies = CopiesOf(key);
    if (!copies) return indexed;
    void* best = nullptr;
    float bestDist = 0.f;
    bool anyLive = false;
    for (const ue_wrap::CachedObjRef& ref : *copies) {
        void* const c = ref.Get();
        if (!c) continue;
        anyLive = true;
        if (!e.gone && !coop::building_state::SameClassName(R::ClassNameOf(c), e.cls.c_str())) continue;
        const coop::element::ElementId held = coop::element::Registry::Get().EidForActor(c);
        if (held != coop::element::kInvalidId) {
            if (!e.gone && held == e.eid) return c;
            continue;  // bound to another piece
        }
        ue_wrap::FVector there;
        const float d = ue_wrap::engine::TryGetActorLocation(c, there) ? Dist2(there, e.at) : std::numeric_limits<float>::max();
        if (!best || d < bestDist) {
            best = c;
            bestDist = d;
        }
    }
    if (best) return best;
    return anyLive ? nullptr : indexed;
}

// `catchUp`: a miss first catches the object index up (one op, asked alone). A batch catches it up once and asks without.
Outcome TryOnce(const Entry& e, bool catchUp) {
    const std::wstring& key = e.byOrig ? e.orig : e.key;
    void* actor = nullptr;
    switch (catchUp ? KI::ResolveIn(KI::Lane::Building, key, &actor) : KI::ResolveInNow(KI::Lane::Building, key, &actor)) {
    case KI::Read::Pending: return Outcome::Pending;
    case KI::Read::Miss:    return Outcome::Absent;
    case KI::Read::Hit:     break;
    }
    void* const own = OwnCopy(e, key, actor);
    if (!own) {
        if (e.gone) return Outcome::Absent;  // every copy of the key is a piece the host named: none is the lost one
        UE_LOGW("building_adopt: eid=%u key='%ls' -- every copy here is bound to another piece or is another class -- not bound",
                e.eid, key.c_str());
        return Outcome::Refused;
    }
    return e.gone ? Delete(e, own) : Bind(e, own);
}

void NoteLacking(const Entry& e) {
    if (++g_tally.lacking <= kNamedLacking)
        UE_LOGI("building_adopt: the host's '%ls' eid=%u key='%ls' has no copy here", e.cls.c_str(), e.eid, e.key.c_str());
}

// Settle one entry's outcome into the tally and the queues. `ended`: the end op has arrived, so a key that read no copy
// goes on to its origKey now instead of waiting for the end.
void Settle(Entry e, Outcome o, bool ended, bool catchUp) {
    for (;;) {
        switch (o) {
        case Outcome::Done:
            if (e.gone) {
                ++g_tally.deleted;
                return;
            }
            ++g_tally.adopted;
            if (e.byOrig) ++g_tally.byOrig;
            Record(e, Resolution::Bound);
            return;
        case Outcome::Refused:
            ++g_tally.refused;
            Record(e, Resolution::Refused);
            return;
        case Outcome::Pending:
            e.onWatch = false;
            Record(e, Resolution::Pending);
            g_pending.push_back(std::move(e));
            return;
        case Outcome::WatchWait:
            e.onWatch = true;
            Record(e, Resolution::Pending);
            g_pending.push_back(std::move(e));
            return;
        case Outcome::Absent:
            if (e.gone) {  // the copy is not here either: nothing to delete
                ++g_tally.goneAbsent;
                return;
            }
            if (e.byOrig || e.orig == e.key) {
                NoteLacking(e);
                Record(e, Resolution::Lacking);
                return;
            }
            if (!ended) {
                Record(e, Resolution::Pending);
                g_origPass.push_back(std::move(e));
                return;
            }
            e.byOrig = true;
            o = TryOnce(e, catchUp);
            continue;
        }
    }
}

void SettleIfDue() {
    if (!g_endSeen || !g_pending.empty() || g_settledSaid) return;
    g_settledSaid = true;
    UE_LOGI("building_adopt: the host's replay settled: %d adopted (%d by the key they were found with), %d with no copy "
            "here, %d copies destroyed as gone (%d already absent), %d refused, %d unresolved",
            g_tally.adopted, g_tally.byOrig, g_tally.lacking, g_tally.deleted, g_tally.goneAbsent, g_tally.refused,
            g_tally.unresolved);
    coop::dev::building_join_drill::NoteSettled(g_tally.unresolved);  // [dev] the join drill's verdict point (a latched read when off)
    if (g_onSettled) g_onSettled();
}

}  // namespace

Resolution ResolutionOf(uint32_t eid) {
    const auto it = g_resolution.find(eid);
    return it == g_resolution.end() ? Resolution::Unknown : it->second;
}

bool ReplaySettled() { return g_settledSaid; }

void OnReplaySettled(void (*fn)()) { g_onSettled = fn; }

Resolution AdoptLive(uint32_t eid, const std::wstring& key, const std::wstring& cls, const ue_wrap::FVector& at) {
    UE_ASSERT_GAME_THREAD("building_adopt::AdoptLive");
    const Entry e{eid, key, key, cls, at, false, false};
    Resolution r = Resolution::Pending;
    switch (TryOnce(e, /*catchUp=*/true)) {
    case Outcome::Done:    r = Resolution::Bound; break;
    case Outcome::Absent:  r = Resolution::Lacking; break;
    case Outcome::Refused: r = Resolution::Refused; break;
    case Outcome::Pending:
    case Outcome::WatchWait: return Resolution::Pending;  // not an answer yet: the caller asks again
    }
    Record(e, r);
    return r;
}

void OnPiece(uint32_t eid, const std::wstring& key, const std::wstring& origKey, const std::wstring& cls,
             const ue_wrap::FVector& at) {
    UE_ASSERT_GAME_THREAD("building_adopt::OnPiece");
    BeginReplayIfNew();
    if (BJD::CurrentArm() == BJD::Arm::AdoptOff) {  // [dev] the join drill's red
        static bool sSaid = false;
        if (!sSaid) {
            sSaid = true;
            UE_LOGW("building_adopt: [dev] building_join_drill=adopt_off -- no piece is bound");
        }
        return;
    }
    Entry e{eid, key, origKey, cls, at, false, false};
    if (BSD::SkipsAdoption()) {  // [dev] the building state drill's red: the piece is answered as lacking, no copy looked up
        static bool sSaid = false;
        if (!sSaid) {
            sSaid = true;
            UE_LOGW("building_adopt: [dev] building_state_drill=dupe_on_rejoin -- no piece of the replay is bound");
        }
        Record(e, Resolution::Lacking);
        return;
    }
    const Outcome o = TryOnce(e, /*catchUp=*/true);
    Settle(std::move(e), o, g_endSeen, /*catchUp=*/true);
}

void OnGone(const std::wstring& key, const ue_wrap::FVector& at) {
    UE_ASSERT_GAME_THREAD("building_adopt::OnGone");
    BeginReplayIfNew();
    Entry e{0, key, key, std::wstring(), at, false, true};
    const Outcome o = TryOnce(e, /*catchUp=*/true);
    Settle(std::move(e), o, g_endSeen, /*catchUp=*/true);
}

void OnEnd() {
    UE_ASSERT_GAME_THREAD("building_adopt::OnEnd");
    BeginReplayIfNew();
    g_endSeen = true;
    std::vector<Entry> pass;
    pass.swap(g_origPass);
    if (!pass.empty()) KI::CatchUp();  // one catch-up for the batch, not one per entry that misses
    for (Entry& e : pass) {
        e.byOrig = true;
        const Outcome o = TryOnce(e, /*catchUp=*/false);
        Settle(std::move(e), o, true, /*catchUp=*/false);
    }
    SettleIfDue();
}

void Tick() {
    coop::building_lifecycle::Tick();  // the lane's own per-tick work rides this call, the lane's one carrier in the pump
    if (g_pending.empty()) return;
    UE_ASSERT_GAME_THREAD("building_adopt::Tick");
    // The table's version is read each tick, as cord_sync, garbage_bin_sync, woodchipper_sync and glowstick_struck read it
    // for the keys they wait on (src/coop/interactables/cord_sync.cpp): the index offers no callback for it.
    const uint64_t v = KI::Version();
    // A gone that waits for the nail watch is asked again when the watch settles: the gate offers no callback for it, only
    // the settled answer (ue_wrap::script_gate::NameWatchSettled), a read of a flag.
    const bool watchSettled = coop::building_join::NailWatchSettled();
    const bool last = g_endSeen && coop::join_membership_sweep::HasLoadTailQuiesced();
    if (v == g_triedVersion && watchSettled == g_triedWatch && !last) return;
    g_triedVersion = v;
    g_triedWatch = watchSettled;
    std::vector<Entry> again;
    again.swap(g_pending);
    KI::CatchUp();  // one catch-up for the batch, not one per entry that misses
    for (Entry& e : again) {
        const Outcome o = TryOnce(e, /*catchUp=*/false);
        Settle(std::move(e), o, g_endSeen, /*catchUp=*/false);
    }
    if (last) {
        for (const Entry& e : g_pending) {
            Record(e, Resolution::Unresolved);
            UE_LOGW("building_adopt: the host's %s for key='%ls' (eid=%u) %s -- left as it is", e.gone ? "gone" : "piece",
                    (e.byOrig ? e.orig : e.key).c_str(), e.eid,
                    e.onWatch ? "waited for the nail watch to settle and it did not before the load tail ended"
                              : "could not be looked up here (the key index could not answer)");
        }
        g_tally.unresolved += static_cast<int>(g_pending.size());
        g_pending.clear();
    }
    SettleIfDue();
}

void Reset() {
    g_pending.clear();
    g_origPass.clear();
    g_endSeen = false;
    g_settledSaid = false;
    g_triedVersion = 0;
    g_triedWatch = false;
    g_tally = Tally{};
    g_copies = Copies{};
    g_resolution.clear();
}

}  // namespace coop::building_adopt

// coop/building/building_apply.cpp -- see coop/building/building_apply.h.

#include "coop/building/building_apply.h"

#include "coop/building/building_adopt.h"
#include "coop/building/building_birth.h"  // IsFamilyPiece
#include "coop/building/building_laid.h"  // a laid piece's steps around its load
#include "coop/building/building_join.h"   // DestroyPiece
#include "coop/building/building_lifecycle.h"
#include "coop/building/building_nail.h"
#include "coop/building/building_state.h"
#include "coop/dev/building_state_drill.h"
#include "coop/element/bind_wait.h"
#include "coop/element/building.h"
#include "coop/element/class_load_wait.h"
#include "coop/element/identity_create.h"  // CreateOrAdoptBuildingMirror
#include "coop/element/mirror_managers.h"  // BuildingMirrors
#include "coop/props/join_membership_sweep.h"  // HasLoadTailQuiesced
#include "coop/props/prop_key_index.h"
#include "coop/props/prop_synth_key.h"  // ResolveSetKeyFn
#include "ue_wrap/actors/custom_wall.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace coop::building_apply {
namespace {

namespace R   = ue_wrap::reflection;
namespace E   = ue_wrap::engine;
namespace SR  = ue_wrap::save_record;
namespace CW  = ue_wrap::custom_wall;
namespace CR  = ue_wrap::class_resolve;
namespace BS  = coop::building_state;
namespace BA  = coop::building_adopt;
namespace KI  = coop::prop_key_index;
namespace BSD = coop::dev::building_state_drill;

constexpr const char* kSite = "BuildingState";  // class_load_wait's name for this module's parked spawns

// An op waiting for its piece: what the host said it is, and its record.
struct Pending {
    std::wstring     cls;
    std::wstring     key;
    SR::SaveRecord   rec;
    bool             damaged = false;
    bool             hasSuffix = false;  // a nail's op: its suffix follows the record
    BS::NailSuffix   suffix;
    const BS::NailSuffix* Suffix() const { return hasSuffix ? &suffix : nullptr; }
};

std::unordered_map<uint32_t, Pending> g_pending;
std::unordered_set<uint32_t> g_tombstones;   // a destroy for an id nothing held, until the replay settled
std::unordered_set<uint32_t> g_parked;       // spawns waiting for their class to load (class_load_wait)
std::vector<uint32_t> g_heldDestroys;        // a destroy waiting for the nail watch to settle
std::vector<uint32_t> g_waitAdopt;           // a lookup that had no answer yet
std::unordered_set<uint32_t> g_waitTail;     // a replay's piece no copy answered for, waiting for the load tail to settle
uint64_t g_askedVersion = 0;                 // the key index's table when g_waitAdopt was last asked
// What the module did since the session or world began, said when it ends.
struct Stats {
    unsigned long long applied = 0;         // a record went into a bound copy
    unsigned long long spawned = 0;         // a copy was built
    unsigned long long destroyed = 0;       // a copy was destroyed
    unsigned long long unknownDestroy = 0;  // a destroy for an id nothing here holds, after the settle
    unsigned long long refused = 0;         // left alone: refused or unresolved adoption, mismatched class or key, a failed spawn
};
Stats g_stats;
int g_applying = 0;

struct Scope {
    Scope() { ++g_applying; }
    ~Scope() { --g_applying; }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;
};

std::string Narrow(const std::wstring& w) {
    std::string s;
    s.reserve(w.size());
    for (wchar_t c : w) s.push_back(static_cast<char>(c & 0xFF));
    return s;
}

bool AcceptsClass(void* cls) { return coop::building_birth::IsFamilyPiece(cls); }

// What a client loads for a wire class name: the twenty wall, poster, laid piece and nail classes, judged before a load from
// the registry's own parent tags and again on the class the load yields.
const CR::Family& BuildingFamily() {
    static constexpr const wchar_t* kBases[] = {L"customWall_C", L"customWall_unfinished_C", L"poster_C", L"nail_C",
                                                L"rug_C",        L"sticker_C",               L"xmaslight_C", L"faucet_C",
                                                L"candle_C"};
    static const CR::Family family{L"a building piece", kBases, sizeof(kBases) / sizeof(kBases[0]), &AcceptsClass};
    return family;
}

// The bound copy of `eid`: its live actor, or null.
coop::element::Building* BoundRow(uint32_t eid, void*& actor) {
    auto* row = coop::element::BuildingMirrors().Get(eid);
    actor = row ? row->LiveActor() : nullptr;
    return actor ? row : nullptr;
}

// The record into the actor by its own loadData, up the class chain; then the crack a damaged host's wall shows.
bool ApplyToLive(void* actor, const std::wstring& cls, const SR::SaveRecord& rec, bool damaged) {
    Scope scope;
    const coop::building_laid::Kind laid = coop::building_laid::KindOfName(cls);
    const coop::building_laid::Kept kept = coop::building_laid::Before(actor, laid);
    if (kept.skip) {  // a finished string of lights is laid once: its load adds every point again
        ++g_stats.applied;
        return true;
    }
    void* const loadFn = R::FindDispatchFunctionCached(R::ClassOf(actor), L"loadData");
    if (!loadFn || !SR::ApplyRecordVia(actor, loadFn, rec, SR::ClassLoad::Immediate, BuildingFamily())) {
        ++g_stats.refused;
        UE_LOGW("building_apply: loadData did not run on the copy of '%ls' key='%ls'", cls.c_str(), rec.key.c_str());
        return false;
    }
    if (damaged && BS::IsHealthWallName(cls)) {
        if (BSD::CurrentArm() == BSD::Arm::CrackOff) {
            static bool sSaid = false;
            if (!sSaid) {
                sSaid = true;
                UE_LOGW("building_apply: [dev] building_state_drill=crack_off -- no crack is written");
            }
        } else {
            float health = 0.f;
            if (!CW::ReadHealth(actor, health) || !CW::SetCrack(actor, health / 100.f)) {
                ++g_stats.refused;
                UE_LOGW("building_apply: the crack of the copy of '%ls' key='%ls' could not be written", cls.c_str(),
                        rec.key.c_str());
            }
        }
    }
    coop::building_laid::After(actor, laid, rec, kept);
    ++g_stats.applied;
    return true;
}

// A nail's record is in, and the link follows: outside the apply's scope, since the link runs the game's own bodies.
// `built`: this client made the copy for the host's birth.
void NoteNail(uint32_t eid, void* actor, const BS::NailSuffix* suffix, const SR::SaveRecord& rec, bool built) {
    if (suffix) coop::building_nail::OnApplied(eid, actor, *suffix, BS::NailBroken(rec), built);
}

// The op for a piece this client holds a bound copy of, checked against what the row says it is.
void ApplyBound(const coop::element::Building& row, void* actor, uint32_t eid, const std::wstring& cls, const SR::SaveRecord& rec,
                bool damaged, const BS::NailSuffix* suffix) {
    if (row.GetTypeName() != Narrow(cls) || row.GetName() != Narrow(rec.key)) {
        ++g_stats.refused;
        UE_LOGW("building_apply: eid=%u names a '%ls' key='%ls' and its copy here is a '%s' key='%s' -- not applied", eid,
                cls.c_str(), rec.key.c_str(), row.GetTypeName().c_str(), row.GetName().c_str());
        return;
    }
    if (ApplyToLive(actor, cls, rec, damaged)) NoteNail(eid, actor, suffix, rec, /*built=*/false);
}

// The key the piece carries, written before the finish as the game's own spawns of keyed classes are.
void WriteKey(void* actor, void* cls, const std::wstring& key) {
    void* const setKey = coop::prop_synth_key::ResolveSetKeyFn(cls);
    const R::FName name = ue_wrap::fname_utils::StringToFName(key);
    ue_wrap::ParamFrame f(setKey);
    if (!setKey || !f.valid() || !f.SetRaw(L"Key", &name, sizeof(name)) || !ue_wrap::Call(actor, f))
        UE_LOGW("building_apply: setKey did not run on the copy being built for key='%ls'", key.c_str());
}

enum class Spawn : uint8_t { Built, Parked, Failed };

// A pending piece is finished with. One that ends unbuilt is told to the nail lane, which holds and marks the id for a copy
// waiting on it: no bind will come, so every route that ends a piece unbuilt ends through here.
void FinishPending(uint32_t eid, bool built) {
    g_pending.erase(eid);
    if (!built) coop::building_nail::OnEndGivenUp(eid);
}

// A piece nothing here answers for: built at the record's transform, keyed, bound to the host's id, finished, loaded.
Spawn SpawnPiece(uint32_t eid);

void RetrySpawn(uint32_t eid) {
    g_parked.erase(eid);
    if (g_pending.find(eid) == g_pending.end()) return;  // a destroy took it
    const Spawn s = SpawnPiece(eid);
    if (s != Spawn::Parked) FinishPending(eid, s == Spawn::Built);
}

Spawn SpawnPiece(uint32_t eid) {
    const auto it = g_pending.find(eid);
    if (it == g_pending.end()) return Spawn::Failed;
    const Pending& p = it->second;
    const CR::Resolved resolved = CR::ResolveClass(p.cls.c_str(), BuildingFamily(), CR::Load::Budgeted);
    if (resolved.state == CR::ClassState::Pending) {
        g_parked.insert(eid);
        coop::element::class_load_wait::ParkSpawn(
            kSite, p.cls, eid, [eid] { RetrySpawn(eid); },
            [eid] { return coop::element::BuildingMirrors().Get(eid) != nullptr; });
        return Spawn::Parked;
    }
    if (resolved.state != CR::ClassState::Found) {
        ++g_stats.refused;
        UE_LOGW("building_apply: eid=%u '%ls' is not a class that can be built here (%s) -- not built", eid, p.cls.c_str(),
                resolved.state == CR::ClassState::Absent ? "absent" : "refused");
        return Spawn::Failed;
    }
    const auto& x = p.rec.xform;  // quat(x,y,z,w), location, scale
    ue_wrap::FVector loc{x[4], x[5], x[6]};
    ue_wrap::FRotator rot = E::QuatToRotator(x[0], x[1], x[2], x[3]);
    ue_wrap::FVector scale{x[7], x[8], x[9]};
    if (BSD::CurrentArm() == BSD::Arm::XformOff) {  // [dev] the drill's red: the copy is built at the origin
        loc = ue_wrap::FVector{0.f, 0.f, 0.f};
        rot = ue_wrap::FRotator{0.f, 0.f, 0.f};
        scale = ue_wrap::FVector{1.f, 1.f, 1.f};
        static bool sSaid = false;
        if (!sSaid) {
            sSaid = true;
            UE_LOGW("building_apply: [dev] building_state_drill=xform_off -- a copy is built at the origin");
        }
    }
    void* const actor = E::BeginDeferredSpawn(resolved.cls, loc, rot, 1, &scale);
    if (!actor) {
        ++g_stats.refused;
        UE_LOGW("building_apply: the spawn of '%ls' for eid=%u did not begin", p.cls.c_str(), eid);
        return Spawn::Failed;
    }
    WriteKey(actor, resolved.cls, p.key);
    const bool bound = coop::element::CreateOrAdoptBuildingMirror(eid, actor, p.key, p.cls, /*senderSlot=*/0);
    {
        Scope scope;
        E::FinishDeferredSpawn(actor, loc, rot, &scale);
    }
    if (!bound) {
        ++g_stats.refused;
        UE_LOGW("building_apply: eid=%u is bound to another actor here -- the copy just built is destroyed", eid);
        E::DestroyActor(actor);
        return Spawn::Failed;
    }
    if (!R::IsLive(actor)) {  // its own begin play ended it
        ++g_stats.refused;
        UE_LOGW("building_apply: the copy built for eid=%u ended in its finish -- no record applied", eid);
        return Spawn::Failed;
    }
    coop::element::bind_wait::OnBound(eid);  // what waited for this piece's bind (a nail's end) replays at the next Pump
    if (ApplyToLive(actor, p.cls, p.rec, p.damaged)) NoteNail(eid, actor, p.Suffix(), p.rec, /*built=*/true);
    ++g_stats.spawned;
    UE_LOGI("building_apply: built '%ls' eid=%u key='%ls' at (%.1f,%.1f,%.1f)", p.cls.c_str(), eid, p.key.c_str(),
            static_cast<double>(loc.X), static_cast<double>(loc.Y), static_cast<double>(loc.Z));
    return Spawn::Built;
}

// Asks how the adoption came out for the waiting piece and acts on it. True when the entry is finished with.
bool ResolveOne(uint32_t eid) {
    const auto it = g_pending.find(eid);
    if (it == g_pending.end()) return true;
    Pending& p = it->second;
    BA::Resolution r = BA::ResolutionOf(eid);
    const bool replayLacking = r == BA::Resolution::Lacking;  // the replay named it and no copy answered
    if (r == BA::Resolution::Unknown) {  // no op of the replay named it: a piece born after, looked up by its key
        const auto& x = p.rec.xform;
        r = BA::AdoptLive(eid, p.key, p.cls, ue_wrap::FVector{x[4], x[5], x[6]});
    }
    switch (r) {
    case BA::Resolution::Bound: {
        void* actor = nullptr;
        auto* const row = BoundRow(eid, actor);
        if (row) ApplyBound(*row, actor, eid, p.cls, p.rec, p.damaged, p.Suffix());
        else ++g_stats.refused;
        FinishPending(eid, /*built=*/row != nullptr);
        return true;
    }
    case BA::Resolution::Lacking:
        // A miss is decided once the join's load tail has settled: a copy the game still loads would stand beside the one
        // built here (the shape of creatures/kerfur_prop_adoption). The entry waits, and Tick asks again.
        if (replayLacking && !coop::join_membership_sweep::HasLoadTailQuiesced()) {
            g_waitTail.insert(eid);
            return false;
        }
        [[fallthrough]];
    case BA::Resolution::Unknown:
        {
            const Spawn s = SpawnPiece(eid);
            if (s == Spawn::Parked) return false;  // its entry stays for the retry
            FinishPending(eid, s == Spawn::Built);
        }
        return true;
    case BA::Resolution::Pending:
        return false;
    case BA::Resolution::Refused:
    case BA::Resolution::Unresolved:
        ++g_stats.refused;
        UE_LOGW("building_apply: eid=%u '%ls' key='%ls' -- the adoption %s a copy here, so none is built beside it", eid,
                p.cls.c_str(), p.key.c_str(), r == BA::Resolution::Refused ? "refused" : "could not look up");
        FinishPending(eid, /*built=*/false);
        return true;
    }
    return true;
}

void DestroyOne(uint32_t eid, void* actor) {
    switch (coop::building_join::DestroyPiece(actor)) {
    case coop::building_join::Destroy::Done:
        ++g_stats.destroyed;
        return;
    case coop::building_join::Destroy::WaitsOnWatch:
        g_heldDestroys.push_back(eid);
        return;
    case coop::building_join::Destroy::WatchDead:
        UE_LOGW("building_apply: the host's destroy of eid=%u is not applied: the watch that holds a nail's drop back is dead, "
                "so the copy here stands", eid);
        return;
    case coop::building_join::Destroy::Failed:
        break;
    }
    UE_LOGW("building_apply: the host's destroy of eid=%u did not destroy the copy here", eid);
}

void OnDestroy(uint32_t eid) {
    if (g_pending.count(eid) > 0) FinishPending(eid, /*built=*/false);  // a nail waiting on it is not told by a bind
    g_waitTail.erase(eid);
    if (g_parked.erase(eid) > 0) {
        coop::element::class_load_wait::Cancel(kSite, eid);
        coop::element::bind_wait::GiveUp(eid, "the host destroyed it before it was built");
    }
    void* actor = nullptr;
    if (BoundRow(eid, actor)) {
        DestroyOne(eid, actor);
        return;
    }
    if (!BA::ReplaySettled()) {  // the adoption may still bind a copy to this id: it goes when it does
        g_tombstones.insert(eid);
        return;
    }
    ++g_stats.unknownDestroy;
}

void Put(const coop::building_state::Decoded& op) {
    void* actor = nullptr;
    if (auto* row = BoundRow(op.eid, actor)) {
        ApplyBound(*row, actor, op.eid, op.cls, op.rec, op.damaged, op.hasSuffix ? &op.suffix : nullptr);
        return;
    }
    // A piece is one entry by its id, and the receive edge bounds the id to the host's element range: that is the table's bound.
    g_pending[op.eid] = Pending{op.cls, op.key, op.rec, op.damaged, op.hasSuffix, op.suffix};
    if (BA::ReplaySettled() && !ResolveOne(op.eid) && BA::ResolutionOf(op.eid) == BA::Resolution::Unknown)
        g_waitAdopt.push_back(op.eid);
}

void OnOp(const coop::building_state::Decoded& op) {
    UE_ASSERT_GAME_THREAD("building_apply::OnOp");
    switch (op.op) {
    case coop::net::kBuildingStateBirth:
    case coop::net::kBuildingStateState: Put(op); return;
    case coop::net::kBuildingStateDestroy: OnDestroy(op.eid); return;
    default: return;
    }
}

// The replay settled: every waiting piece is resolved, and every destroy remembered for it is applied.
void OnSettled() {
    UE_ASSERT_GAME_THREAD("building_apply::OnSettled");
    std::vector<uint32_t> eids;
    eids.reserve(g_pending.size());
    for (const auto& kv : g_pending) eids.push_back(kv.first);
    for (uint32_t eid : eids)
        if (!ResolveOne(eid) && BA::ResolutionOf(eid) == BA::Resolution::Unknown) g_waitAdopt.push_back(eid);
    for (uint32_t eid : g_tombstones) {
        void* actor = nullptr;
        if (BoundRow(eid, actor)) DestroyOne(eid, actor);
        else ++g_stats.unknownDestroy;
    }
    g_tombstones.clear();
}

}  // namespace

void Install() {
    coop::building_state::SetReceiver(&OnOp);
    coop::building_adopt::OnReplaySettled(&OnSettled);
}

void Tick() {
    if (!g_heldDestroys.empty() && coop::building_join::NailWatchSettled()) {
        std::vector<uint32_t> held;
        held.swap(g_heldDestroys);
        for (uint32_t eid : held) {
            void* actor = nullptr;
            if (BoundRow(eid, actor)) DestroyOne(eid, actor);
        }
    }
    // The settle is a level the join sweep raises once and nothing announces to us: read only while such a piece waits.
    if (!g_waitTail.empty() && coop::join_membership_sweep::HasLoadTailQuiesced()) {
        std::vector<uint32_t> waiting(g_waitTail.begin(), g_waitTail.end());
        g_waitTail.clear();
        for (uint32_t eid : waiting) ResolveOne(eid);
    }
    if (!g_waitAdopt.empty() && KI::Version() != g_askedVersion) {
        g_askedVersion = KI::Version();
        std::vector<uint32_t> again;
        again.swap(g_waitAdopt);
        for (uint32_t eid : again)
            if (!ResolveOne(eid)) g_waitAdopt.push_back(eid);
    }
}

void Clear() {
    for (uint32_t eid : g_parked) {
        coop::element::class_load_wait::Cancel(kSite, eid);
        coop::element::bind_wait::GiveUp(eid, "the world changed or the session ended");
    }
    g_parked.clear();
    g_pending.clear();
    g_tombstones.clear();
    g_heldDestroys.clear();
    g_waitAdopt.clear();
    g_waitTail.clear();
    coop::building_state::Clear();
    if (g_stats.applied || g_stats.spawned || g_stats.destroyed || g_stats.unknownDestroy || g_stats.refused)
        UE_LOGI("building_apply: %llu record(s) applied, %llu piece(s) built, %llu destroyed, %llu destroy(s) for an id nothing "
                "held, %llu left alone", g_stats.applied, g_stats.spawned, g_stats.destroyed, g_stats.unknownDestroy,
                g_stats.refused);
    g_stats = Stats{};
}

bool InApply() { return g_applying > 0; }

bool IsPending(uint32_t eid) { return g_pending.find(eid) != g_pending.end(); }

bool DestroyHeld(uint32_t eid) {
    for (uint32_t held : g_heldDestroys)
        if (held == eid) return true;
    return false;
}

}  // namespace coop::building_apply

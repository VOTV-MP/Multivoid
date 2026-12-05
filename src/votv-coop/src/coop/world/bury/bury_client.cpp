// coop/world/bury/bury_client.cpp -- see coop/world/bury/bury_client.h.

#include "coop/world/bury/bury_client.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/mirror_defer.h"
#include "coop/element/registry.h"
#include "coop/interactables/grime_decal_wire.h"
#include "coop/net/net_clock.h"
#include "coop/session/net_pump.h"   // IsInAnnouncedWorld: the index is taken at the announce
#include "coop/world/bury/bury_apply_latch.h"

#include "ue_wrap/actors/prop_flags.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/world/dirthole_item.h"
#include "ue_wrap/world/world_singleton.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::bury_client {
namespace {

namespace N = coop::net;
namespace D = ue_wrap::dirthole_item;
namespace E = ue_wrap::engine;
static_assert(N::kBuryClassCount == D::kClassCount, "a row's class index is the wrapper's: the two counts are one");
using Key     = coop::grime_decal_wire::PlaceKey;
using KeyHash = coop::grime_decal_wire::PlaceKeyHash;

// A mound the host named, as this client holds it: the copy, and for a grab mound the prop it waits for.
struct Bound {
    ue_wrap::CachedObjRef actor;
    uint32_t propEid = 0;     // a grab mound the lane made: its prop's element id
    bool parked = false;      // waiting for that prop's copy, or for it to be shown
    bool propHere = false;    // the prop's copy is bound and waits for its reveal: not a lost prop
    bool pulled = false;      // the host pulled it out while parked: the prop is never buried
    bool saidParked = false;
    uint8_t cls = 0;          // the row's class and place: what the drill's digest hashes, wherever the copy stands
    float at[3] = {};
};

std::unordered_map<uint32_t, Bound> g_bound;
std::unordered_map<uint32_t, uint32_t> g_parkedByEid;   // prop eid -> mound id
// A save-loaded copy, as the index holds it: no row has taken it while `taken` is false.
struct Held {
    ue_wrap::CachedObjRef ref;
    ue_wrap::FVector at{};
    int cls = 0;
    bool taken = false;
};
std::vector<Held> g_held;
std::unordered_map<Key, std::vector<size_t>, KeyHash> g_byPlace;   // g_held's indexes by exact place bits
constexpr float kBindRadiusCm = 2.f;   // a row no copy stands at the exact place of binds the nearest unbound copy of its class within this
uint32_t g_untaken[N::kBuryClassCount] = {};         // the copies of each class no row has taken yet
std::vector<size_t> g_unbound[N::kBuryClassCount];   // the near pass's candidates: g_held's untaken indexes, by class
// A row no copy stands at the exact place of waits for the drain-done: the near pass runs over every such row only after every
// row's exact match is taken, so a row never takes the copy another row's exact place names. A mound the host ends or pulls
// meanwhile is marked on its row.
struct Deferred {
    coop::net::BuryMoundRowPayload row;
    bool gone = false;
    bool pulled = false;
};
std::vector<Deferred> g_deferred;
std::unordered_map<uint32_t, size_t> g_deferredAt;   // row id -> its index in g_deferred
size_t g_deferredHead = 0;                           // the rows before it are placed
bool g_drainPending = false;                         // the drain-done is applied, its held rows are still being placed
uint32_t g_drainHostRows = 0;
constexpr size_t kPlacePerTick = 100;
uint32_t g_endedBeforeBind = 0;                      // deferred rows the host ended before the drain-done: never made
size_t g_indexTotal = 0;      // the copies the index began with
bool g_indexBuilt = false;
bool g_snapshotDone = false;  // the host's prop snapshot ended in this world
uint32_t g_world = 0;
uint32_t g_bindNear = 0;   // rows bound by the radius, with no exact place
uint32_t g_swept = 0;      // the local copies the sweep destroyed
uint32_t g_rows = 0, g_bind = 0, g_spawned = 0, g_spawnFailed = 0, g_dupRows = 0, g_unknownOps = 0, g_buried = 0;
uint32_t g_pulled = 0, g_pullNoProp = 0, g_waitedAtSnapshot = 0;   // g_waitedAtSnapshot: parked mounds when the prop snapshot ended
std::vector<uint32_t> g_propReady;   // prop eids bound since the last tick: a mound parked for one buries at the tick, once its copy is shown
std::vector<ue_wrap::CachedObjRef> g_sweepQueue;   // the local copies no row took, destroyed 100 a tick
size_t g_sweepHead = 0;
constexpr size_t kSweepPerTick = 100;
bool g_revealAsked = false, g_revealOk = false;
uint32_t g_nameUnresolved = 0;   // spawned copies made with no name: the row's name hash named none of the spawner's items
std::vector<D::ItemName> g_items;   // the spawner's item names, read once per world, when a hash row needs them
bool g_itemsRead = false, g_itemsSaid = false, g_nameSaid = false;
uint64_t g_firstRowMs = 0;
bool g_unknownSaid = false, g_failSaid = false;
bool g_afterDrain = false;   // the drain-done was applied in this world
RowHook g_rowHook = nullptr;
BuriedHook g_buriedHook = nullptr;
GoneHook g_goneHook = nullptr;
DrainDoneHook g_drainHook = nullptr;
SweepDoneHook g_sweepHook = nullptr;

// The dev rows of the bury drill, each a one-condition mutation at its seam, resolved once.
bool PlaceOff() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::bury_row_place_off);
    return s;
}
bool SweepOff() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::bury_sweep_off);
    return s;
}
bool NearOff() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::bury_near_bind_off);
    return s;
}
bool ZeroBind() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::bury_zero_bind);
    return s;
}

uint32_t BitsOf(float f) {
    uint32_t b;
    std::memcpy(&b, &f, sizeof(b));
    return b;
}

Key KeyOf(int cls, const ue_wrap::FVector& at) {
    return Key{static_cast<uint32_t>(cls), BitsOf(at.X), BitsOf(at.Y), BitsOf(at.Z)};
}

// Another world's table is forgotten.
void SyncWorld() {
    const uint32_t gen = ue_wrap::world_identity::Generation();
    if (gen == g_world) return;
    g_world = gen;
    g_bound.clear();
    g_parkedByEid.clear();
    g_held.clear();
    g_byPlace.clear();
    for (uint32_t& n : g_untaken) n = 0;
    for (auto& list : g_unbound) list.clear();
    g_deferred.clear();
    g_deferredAt.clear();
    g_deferredHead = 0;
    g_drainPending = false;
    g_endedBeforeBind = 0;
    g_indexTotal = 0;
    g_indexBuilt = false;
    g_snapshotDone = false;
    g_bindNear = g_swept = 0;
    g_rows = g_bind = g_spawned = g_spawnFailed = g_dupRows = g_unknownOps = g_buried = 0;
    g_pulled = g_pullNoProp = g_waitedAtSnapshot = g_nameUnresolved = 0;
    g_propReady.clear();
    g_sweepQueue.clear();
    g_sweepHead = 0;
    g_items.clear();
    g_itemsRead = g_itemsSaid = g_nameSaid = false;
    D::ForgetFailedLoads();
    g_firstRowMs = 0;
    g_unknownSaid = g_failSaid = false;
    g_afterDrain = false;
}

// The save-loaded copies this client holds: the game's own list, read once, when the first row of the drain comes. Each is found by
// its class and the float bits of its place, and, for a row the bits do not find, by the nearest of its class within kBindRadiusCm.
void OnPropRevealed(uint32_t eid);

// A client takes a slot of the mirror layer's reveal listeners the first time it builds its index (a host never does): a grab mound
// parked for a prop's reveal buries it then.
void AskReveal() {
    if (g_revealAsked) return;
    g_revealAsked = true;
    g_revealOk = coop::mirror_defer::OnReveal(&OnPropRevealed);
    if (!g_revealOk) UE_LOGE("bury: the mirror layer's reveal list is full -- a grab mound's prop is buried at once, shown or not");
}

void BuildIndex() {
    if (g_indexBuilt) return;
    g_indexBuilt = true;
    AskReveal();
    std::vector<void*> held;
    if (!D::ReadHeld(held)) {
        UE_LOGW("bury: the gamemode's mound list does not read on this client -- no row binds a save-loaded copy");
        return;
    }
    for (void* actor : held) {
        const int cls = D::ClassIndexOf(actor);
        Held h;
        if (cls < 0 || !E::TryGetActorLocation(actor, h.at)) continue;
        h.cls = cls;
        h.ref.Set(actor);
        g_byPlace[KeyOf(cls, h.at)].push_back(g_held.size());
        g_held.push_back(h);
        ++g_untaken[cls];
    }
    g_indexTotal = g_held.size();
}

// The copy standing at the exact place bits of a row, unbound; null when there is none. The first pass of the bind: every row runs
// it as it arrives.
void* TakeExact(int cls, const ue_wrap::FVector& at) {
    if (ZeroBind()) return nullptr;   // the red arm: no row binds a copy
    const auto it = g_byPlace.find(KeyOf(cls, at));
    if (it == g_byPlace.end()) return nullptr;
    while (!it->second.empty()) {
        Held& h = g_held[it->second.back()];
        it->second.pop_back();
        if (h.taken) continue;
        if (void* actor = h.ref.Get()) {
            h.taken = true;
            --g_untaken[cls];
            return actor;
        }
    }
    return nullptr;
}

// The row's name as a hash, to compare with a copy's own: the hash a hash row carries, else the hash of the plain name; 0 when it
// is unknown (an unread name crossed as 0).
uint64_t NameHashOfRow(const N::BuryMoundRowPayload& row) {
    uint64_t hash = 0;
    if ((row.flags & N::kBuryFlagNameHash) != 0) return coop::bury_wire::NameHashOf(row, &hash) ? hash : 0;
    return D::HashName(std::wstring(row.name, row.name + row.nameLen));
}

// The near pass's candidate lists: the copies no row took, by class, built once when the drain-done starts the pass.
void ListUnbound() {
    for (auto& list : g_unbound) list.clear();
    for (size_t i = 0; i < g_held.size(); ++i)
        if (!g_held[i].taken) g_unbound[g_held[i].cls].push_back(i);
}

// The second pass of the bind: the nearest unbound copy of the row's class within kBindRadiusCm whose grab and name are the row's
// (a copy that holds a buried prop is not a plain mound's, and two mounds that lie close are told apart by what they hold). A
// copy whose grab or name does not read is not taken: the row spawns instead. Null when there is none.
void* TakeNear(const N::BuryMoundRowPayload& row) {
    if (ZeroBind() || NearOff() || g_untaken[row.cls] == 0) return nullptr;   // the red arms: the near pass binds nothing
    const bool grab = (row.flags & N::kBuryFlagGrab) != 0;
    const uint64_t wantHash = NameHashOfRow(row);
    const ue_wrap::FVector at{row.place[0], row.place[1], row.place[2]};
    Held* best = nullptr;
    float bestSq = kBindRadiusCm * kBindRadiusCm;
    for (const size_t i : g_unbound[row.cls]) {
        Held& h = g_held[i];
        if (h.taken) continue;
        const float dx = h.at.X - at.X, dy = h.at.Y - at.Y, dz = h.at.Z - at.Z;
        const float sq = dx * dx + dy * dy + dz * dz;
        if (sq > bestSq) continue;
        void* const actor = h.ref.Get();
        if (!actor) continue;
        D::Mound copy;
        D::ReadPartial(actor, copy);
        if ((copy.unread & (D::kUnreadGrab | D::kUnreadName)) != 0 || copy.grab != grab) continue;
        if (wantHash != 0 && copy.nameHash != wantHash) continue;
        bestSq = sq;
        best = &h;
    }
    if (!best) return nullptr;
    best->taken = true;
    --g_untaken[row.cls];
    ++g_bindNear;
    return best->ref.Get();
}

// The game's own buryItem, once, with the prop's copy.
void Bury(uint32_t id, void* prop) {
    const auto it = g_bound.find(id);
    if (it == g_bound.end()) return;
    Bound& b = it->second;
    b.parked = false;
    g_parkedByEid.erase(b.propEid);
    void* const mound = b.actor.Get();
    if (!mound || b.pulled) return;
    if (D::BuryItem(mound, prop)) {
        ++g_buried;
        if (g_buriedHook) g_buriedHook(id, b.propEid, prop);
    }
    else UE_LOGW("bury: the game's buryItem did not dispatch on mound id %u", id);
}

// The game's buryItem hides the prop's copy, and the mirror layer shows a copy at its reveal (coop/element/mirror_defer) with its
// collision on: a copy buried before that is shown again. So a copy still hidden by the layer is buried when the layer reveals it
// (OnPropRevealed); any other now.
void BuryWhenShown(uint32_t id, uint32_t eid, void* prop) {
    coop::mirror_defer::HideInfo info{};
    const auto it = g_bound.find(id);
    if (g_revealOk && it != g_bound.end() && coop::mirror_defer::HideInfoOf(eid, info)) {
        it->second.parked = true;
        it->second.propHere = true;
        g_parkedByEid[eid] = id;
        return;
    }
    Bury(id, prop);
}

// A spawned copy's name, from a row that carries its hash: the spawner's own table of names (its loot and every area's items),
// hashed as the host hashed its own. The copy is made either way; a hash that names none is said and counted, and the copy is
// made with no name. The table is read once per world, after a read succeeds; a read that fails is asked again at the next hash row.
// No row crosses as a hash on the rig's save (its longest name is 21 bytes of the wire's 48), so this path runs only under the dev
// forcing row; a player-buried item's name is not in the table and resolves only if it is also a loot name.
std::string ResolveName(const N::BuryMoundRowPayload& row) {
    uint64_t hash = 0;
    if (coop::bury_wire::NameHashOf(row, &hash) && hash != 0) {
        if (!g_itemsRead) {
            const char* why = nullptr;
            g_itemsRead = D::ReadItemNames(g_items, &why);
            if (!g_itemsRead && !g_itemsSaid) {
                g_itemsSaid = true;
                UE_LOGW("bury: the spawner's item names do not read whole on this client: %s (asked again at the next hash row)",
                        why ? why : "unknown");
            }
        }
        for (const D::ItemName& item : g_items)
            if (item.hash == hash) return item.name;
    }
    ++g_nameUnresolved;
    if (!g_nameSaid) {
        g_nameSaid = true;
        UE_LOGW("bury: mound id %u's name hash %016llx names none of the spawner's %zu items: its copy is made with no name (counted)",
                row.id, static_cast<unsigned long long>(hash), g_items.size());
    }
    return std::string();
}

// A row's mound as the wrapper makes one; a hash row's name is resolved at the spawn.
D::Mound MoundOf(const N::BuryMoundRowPayload& row) {
    D::Mound m;
    m.cls = row.cls;
    m.at = ue_wrap::FVector{row.place[0], row.place[1], row.place[2]};
    m.yaw = row.yaw;
    if ((row.flags & N::kBuryFlagNameHash) == 0) m.name.assign(row.name, row.nameLen);
    m.time = row.time;
    m.s = row.s;
    m.grab = (row.flags & N::kBuryFlagGrab) != 0;
    m.showItem = (row.flags & N::kBuryFlagShowItem) != 0;
    return m;
}

// The row's copy is `actor`, bound or just spawned: it is held by the row's id, and a grab mound the lane made waits for its prop.
void Settle(const N::BuryMoundRowPayload& row, const D::Mound& m, void* actor, bool spawned) {
    Bound b;
    b.actor.Set(actor);
    b.cls = row.cls;
    std::memcpy(b.at, row.place, sizeof(b.at));
    g_bound[row.id] = b;
    // A save-loaded copy holds its buried prop by the game's own load (its intComs path finds the prop within 5 cm); a copy the lane
    // made holds none until the prop's copy is here.
    if (spawned && m.grab) {
        Bound& mine = g_bound[row.id];
        mine.propEid = row.propEid;
        if (void* prop = coop::element::LivePropActor(row.propEid)) {
            BuryWhenShown(row.id, row.propEid, prop);
        } else {
            mine.parked = true;
            g_parkedByEid[row.propEid] = row.id;
        }
    }
    if (g_rowHook) g_rowHook(row.id, actor, g_afterDrain);
}

// A row no copy stands at the exact place of: the near pass (`near`, during the drain-done's resolution) binds it to a copy, else the
// lane spawns its copy, inside the apply latch.
void Place(const N::BuryMoundRowPayload& row, bool near) {
    D::Mound m = MoundOf(row);
    void* actor = near ? TakeNear(row) : nullptr;
    const bool spawned = actor == nullptr;
    if (spawned) {
        if (PlaceOff()) m.at.X += 50.f;   // the red arm: the copy stands 50 cm off the row's place
        if ((row.flags & N::kBuryFlagNameHash) != 0) m.name = ResolveName(row);
        {
            coop::bury_apply_latch::Scope latch;   // the copy this lane makes passes the choke; nothing else does
            actor = D::Spawn(m);
        }
        if (!actor) {
            ++g_spawnFailed;
            if (!g_failSaid) {
                g_failSaid = true;
                UE_LOGW("bury: a mound row could not be made here (class %d, id %u; said once, the rest are counted)", row.cls,
                        row.id);
            }
            return;
        }
        ++g_spawned;
    } else {
        ++g_bind;
    }
    Settle(row, m, actor, spawned);
}

// A row: bound at once to the copy at its exact place bits; else held for the drain-done's near pass while the drain runs, and
// spawned at once after it (the save-loaded copies are then all taken or swept).
void ApplyRow(const N::BuryMoundRowPayload& row) {
    if (g_bound.count(row.id) || g_deferredAt.count(row.id)) {
        ++g_dupRows;
        return;
    }
    BuildIndex();
    if (g_rows++ == 0) g_firstRowMs = N::NowMs();
    if (void* const actor = TakeExact(row.cls, ue_wrap::FVector{row.place[0], row.place[1], row.place[2]})) {
        ++g_bind;
        Settle(row, MoundOf(row), actor, false);
        return;
    }
    if (g_afterDrain) return Place(row, false);
    g_deferredAt[row.id] = g_deferred.size();
    g_deferred.push_back(Deferred{row});
}

void ApplyGone(uint32_t id) {
    const auto held = g_deferredAt.find(id);
    if (held != g_deferredAt.end()) {   // its row waits for the drain-done: it is never made
        g_deferred[held->second].gone = true;
        return;
    }
    const auto it = g_bound.find(id);
    if (it == g_bound.end()) return;
    if (g_goneHook) g_goneHook(id, it->second.propEid);
    if (void* mound = it->second.actor.Get()) E::DestroyActor(mound);
    if (it->second.parked) g_parkedByEid.erase(it->second.propEid);
    g_bound.erase(it);
}

// The reveal's prop part, on the copy: pullOut, the hole's own setPropProps(false x4) (dirthole.cpp:558; pullOut itself holds
// none), then digUp.
void ApplyPulled(uint32_t id) {
    const auto held = g_deferredAt.find(id);
    if (held != g_deferredAt.end()) {   // its row waits for the drain-done: the pull-out is replayed once its copy is here
        g_deferred[held->second].pulled = true;
        return;
    }
    const auto it = g_bound.find(id);
    if (it == g_bound.end()) return;
    Bound& b = it->second;
    if (b.parked) {
        b.pulled = true;   // its prop is not here yet, so the copy never buries it
        return;
    }
    void* const mound = b.actor.Get();
    void* const ac = mound ? D::AcOf(mound) : nullptr;
    if (!ac) {
        ++g_pullNoProp;
        return;
    }
    D::PullOut(mound);
    ue_wrap::prop::CallSetPropProps(ac, false, false, false, false);
    D::DigUp(ac);
    ++g_pulled;
}

// The sweep's end: the copies are destroyed, and the drain-done is finished for the drill's hook.
void FinishSweep() {
    if (g_sweepQueue.empty()) return;
    UE_LOGI("bury: sweep done: %u mound(s) destroyed", g_swept);
}

// Destroys up to kSweepPerTick of the queued copies; when the queue is spent, the sweep is done and the drill's sweep hook is told.
void DrainSweep() {
    if (g_sweepHead >= g_sweepQueue.size()) return;
    const size_t end = std::min(g_sweepQueue.size(), g_sweepHead + kSweepPerTick);
    for (; g_sweepHead < end; ++g_sweepHead) {
        if (void* actor = g_sweepQueue[g_sweepHead].Get()) {
            E::DestroyActor(actor);
            ++g_swept;
        }
    }
    if (g_sweepHead < g_sweepQueue.size()) return;
    FinishSweep();
    g_sweepQueue.clear();
    g_sweepHead = 0;
    if (g_sweepHook) g_sweepHook();
}

// The rows held for the drain-done: each takes the near pass's copy or is spawned (up to kPlacePerTick of them a tick, as the sweep
// is paced), and a pull-out the host sent meanwhile is replayed on it. Every row's exact match was taken as it arrived, so a copy
// here is one no row names by its place. A row leaves g_deferredAt as it is placed, so an end or a pull-out of its id then finds its
// bound copy. True when none is left.
bool PlaceDeferred() {
    size_t placed = 0;
    while (g_deferredHead < g_deferred.size() && placed < kPlacePerTick) {
        const Deferred d = g_deferred[g_deferredHead++];
        g_deferredAt.erase(d.row.id);
        if (d.gone) {
            ++g_endedBeforeBind;
            continue;
        }
        Place(d.row, true);
        ++placed;
        if (d.pulled) ApplyPulled(d.row.id);
    }
    if (g_deferredHead < g_deferred.size()) return false;
    g_deferred.clear();
    g_deferredAt.clear();
    g_deferredHead = 0;
    return true;
}

void FinishDrainDone();

// The drain-done: the held rows are placed (paced), then the sweep of every local mound no row took (100 a tick), unless most of
// this client's own were left over. A row that arrives while the placing runs joins it.
void ApplyDrainDone(uint32_t hostRows) {
    BuildIndex();
    if (!g_deferred.empty()) ListUnbound();
    g_drainPending = true;
    g_drainHostRows = hostRows;
    if (PlaceDeferred()) {
        g_drainPending = false;
        FinishDrainDone();
    }
}

void FinishDrainDone() {
    const uint32_t hostRows = g_drainHostRows;
    std::vector<void*> left;
    for (Held& h : g_held)
        if (!h.taken)
            if (void* actor = h.ref.Get()) left.push_back(actor);
    g_swept = 0;
    const bool valve = g_indexTotal > 0 && left.size() * 2 > g_indexTotal;
    const bool off = SweepOff();   // the red arm: nothing is destroyed
    g_sweepQueue.clear();
    g_sweepHead = 0;
    if (!valve && !off) {
        for (void* actor : left) {
            ue_wrap::CachedObjRef ref;
            ref.Set(actor);
            g_sweepQueue.push_back(ref);
        }
    }
    g_held.clear();
    g_byPlace.clear();
    for (uint32_t& n : g_untaken) n = 0;
    for (auto& list : g_unbound) list.clear();
    g_afterDrain = true;
    UE_LOGI("bury: drain-done rows=%u applied=%u bound=%u spawned=%u failed=%u dup=%u unknownOps=%u bytes=%u ms=%llu local=%zu "
            "unbound=%zu sweepQueued=%zu buried=%u pulled=%u pullNoProp=%u waitedAtSnapshot=%u waiting=%zu nameUnresolved=%u "
            "nearBound=%u endedBeforeBind=%u",
            hostRows, g_rows, g_bind, g_spawned, g_spawnFailed, g_dupRows, g_unknownOps,
            static_cast<unsigned>(g_rows * sizeof(N::BuryMoundRowPayload)),
            static_cast<unsigned long long>(g_firstRowMs ? N::NowMs() - g_firstRowMs : 0), g_indexTotal, left.size(),
            g_sweepQueue.size(), g_buried, g_pulled, g_pullNoProp, g_waitedAtSnapshot, g_parkedByEid.size(), g_nameUnresolved,
            g_bindNear, g_endedBeforeBind);
    if (valve)
        UE_LOGW("bury: the valve held the sweep: more than half of this client's own mounds (%zu of %zu) found no row, so none is "
                "destroyed and the world holds two of each", left.size(), g_indexTotal);
    if (g_snapshotDone) OnPropSnapshotComplete();
    if (g_drainHook) g_drainHook();
    if (g_sweepQueue.empty()) {   // nothing to destroy: the sweep is done at once
        if (g_sweepHook) g_sweepHook();
        return;
    }
    DrainSweep();
}

// The mirror layer showed a prop's copy: a mound parked for it buries it now.
void OnPropRevealed(uint32_t eid) {
    if (g_parkedByEid.empty()) return;   // runs once per revealed mirror of a join: nothing parked is the common case
    const auto it = g_parkedByEid.find(eid);
    if (it == g_parkedByEid.end()) return;
    const uint32_t id = it->second;
    if (void* prop = coop::element::LivePropActor(eid)) Bury(id, prop);
}

// The props bound since the last tick, the next tick: by then the mirror layer has hidden a fresh spawn (it does so right after
// the bind), so a copy it hides waits for its reveal and any other is buried.
void DrainPropReady() {
    std::vector<uint32_t> ready;
    ready.swap(g_propReady);
    for (const uint32_t eid : ready) {
        const auto it = g_parkedByEid.find(eid);
        if (it == g_parkedByEid.end()) continue;   // buried at its reveal meanwhile
        const uint32_t id = it->second;
        if (void* prop = coop::element::LivePropActor(eid)) BuryWhenShown(id, eid, prop);
    }
}

}  // namespace

void OnMessage(const coop::bury_wire::Message& msg) {
    SyncWorld();
    switch (msg.op) {
    case N::bury_op::kMoundRow:
        ApplyRow(msg.row);
        return;
    case N::bury_op::kMoundDrainDone:
        ApplyDrainDone(msg.rows);
        return;
    default:
        break;
    }
    // An end or a pull-out: for an id this client never bound, a counted drop (a row that could not be made, or one of another world).
    if (!g_bound.count(msg.id) && !g_deferredAt.count(msg.id)) {
        ++g_unknownOps;
        if (!g_unknownSaid) {
            g_unknownSaid = true;
            UE_LOGW("bury: a mound op %u names id %u, which this client never bound -- dropped (said once, the rest are counted)",
                    static_cast<unsigned>(msg.op), msg.id);
        }
        return;
    }
    if (msg.op == N::bury_op::kMoundGone) ApplyGone(msg.id);
    else ApplyPulled(msg.id);
}

void Tick() {
    SyncWorld();
    // The index is the world-ready snapshot: taken at this client's announce, so what a world gains later is not in it. A host
    // never announces, so this reads one atomic there.
    if (!g_indexBuilt && coop::net_pump::HasAnnouncedWorldReady()) {
        void* const gm = ue_wrap::world_singleton::Gamemode();
        if (gm && coop::net_pump::IsInAnnouncedWorld(gm)) BuildIndex();
    }
    if (!g_propReady.empty()) DrainPropReady();
    if (g_drainPending && PlaceDeferred()) {   // the sweep starts in the call that spends the last held row
        g_drainPending = false;
        FinishDrainDone();
        return;
    }
    if (!g_drainPending) DrainSweep();
}

void OnPropBound(uint32_t eid, void* actor) {
    (void)actor;   // the copy is read again at the tick: a mound is buried once the copy is shown
    if (g_parkedByEid.empty()) return;
    const auto it = g_parkedByEid.find(eid);
    if (it == g_parkedByEid.end()) return;
    const auto b = g_bound.find(it->second);
    if (b != g_bound.end()) b->second.propHere = true;
    g_propReady.push_back(eid);
}

void SetRowHook(RowHook hook) { g_rowHook = hook; }

void SetBuriedHook(BuriedHook hook) { g_buriedHook = hook; }

void SetGoneHook(GoneHook hook) { g_goneHook = hook; }

void SetDrainDoneHook(DrainDoneHook hook) { g_drainHook = hook; }

void SetSweepDoneHook(SweepDoneHook hook) { g_sweepHook = hook; }

bool SweepQueueHolds(void* actor) {
    if (!actor) return false;
    for (size_t i = g_sweepHead; i < g_sweepQueue.size(); ++i)
        if (g_sweepQueue[i].Raw() == actor) return true;
    return false;
}

void CountsOf(JoinCounts& out) {
    out.bound = g_bind;
    out.spawned = g_spawned;
    out.swept = g_swept;
    out.queued = static_cast<uint32_t>(g_sweepQueue.size());
    out.local = static_cast<uint32_t>(g_indexTotal);
    out.nearBound = g_bindNear;
    out.unresolved = g_nameUnresolved;
}

void DigestBound(uint32_t& count, uint64_t& digest) {
    count = 0;
    digest = 0;
    for (const auto& kv : g_bound) {
        if (!kv.second.actor.Get()) continue;
        digest += coop::bury_wire::PlaceHash(kv.second.cls, kv.second.at);
        ++count;
    }
}

void OnPropSnapshotComplete() {
    g_snapshotDone = true;
    for (auto& kv : g_bound) {
        Bound& b = kv.second;
        if (!b.parked || b.propHere || b.saidParked) continue;
        b.saidParked = true;
        ++g_waitedAtSnapshot;
        UE_LOGW("bury: the host's prop snapshot ended and mound id %u still waits for its prop (eid %u); a prop that binds later "
                "still takes it (counted)", kv.first, b.propEid);
    }
}

}  // namespace coop::bury_client

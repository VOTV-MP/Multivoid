// coop/interactables/grime_decal_client.cpp -- see coop/interactables/grime_decal_client.h.

#include "coop/interactables/grime_decal_client.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/death_seam.h"
#include "coop/element/object_scan_hub.h"
#include "coop/interactables/decal_end_tally.h"
#include "coop/interactables/grime_decal_wire.h"
#include "coop/interactables/grime_judge.h"
#include "coop/interactables/grime_sync.h"
#include "coop/net/session.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/grime.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <utility>

namespace coop::grime_decal_client {
namespace {

namespace R  = ue_wrap::reflection;
namespace G  = ue_wrap::grime;
namespace E  = ue_wrap::engine;
namespace DS = coop::element::death_seam;
namespace W  = coop::grime_decal_wire;
namespace N  = coop::net;

// Two decals at one place whose orientations agree to this |dot| are one decal's orientation read two ways (the measured
// twin pair: 0.7071 against each other, 1.0 between the host's reading and the client's of the same one).
constexpr float kSameTurn = 0.999f;
// Elements still waiting for a decal, and debts, together; past it the oldest is dropped, counted and said.
constexpr size_t kBound = 4096;

// A decal of this world as the client names it: its place, its class, its orientation, and whether an element holds it.
struct Known {
    ue_wrap::CachedObjRef ref;
    W::PlaceKey key;
    float q[4] = {};
    bool bound = false;
    uint64_t wordEntry = 0;   // the inbox entry of the word that made or claimed it; 0: the hub added it
};

// An element the host told of: its generation, its place, the orientation and twin count the bind named, the value the host
// last gave (or this copy's last ask), and the decal it is bound to, if any (PENDING: none). The decal is held by a slot-and-serial
// reference and written through Get() alone: a decal that ended here with no end seen (a record the seam dropped) reads null.
struct Elem {
    uint8_t gen = 0;
    W::PlaceKey key;
    float q[4] = {};
    uint8_t twins = 1;
    float value = 0.f;
    ue_wrap::CachedObjRef actor;
    uint64_t seq = 0;   // when it began waiting
    bool Bound() const { return actor.Raw() != nullptr; }
};

struct Debt {
    uint32_t count = 0;
    uint64_t seq = 0;
};

coop::net::Session* g_session = nullptr;
std::unordered_map<uint16_t, Elem> g_elems;
std::unordered_map<void*, uint16_t> g_byActor;                       // bound decals by address (an identity, never dereferenced)
std::unordered_map<void*, Known> g_known;                            // every decal of this world the lane has met
std::unordered_map<W::PlaceKey, std::vector<void*>, W::PlaceKeyHash> g_unbound;
std::unordered_map<W::PlaceKey, std::vector<uint16_t>, W::PlaceKeyHash> g_pendingAt;
std::unordered_map<W::PlaceKey, Debt, W::PlaceKeyHash> g_debts;
size_t   g_pending = 0, g_debtTotal = 0;
uint64_t g_seq = 0;
uint32_t g_world = 0, g_announcedWorld = 0;
uint32_t g_binds = 0, g_dropped = 0, g_overBound = 0, g_ownEnds = 0, g_debtsPaid = 0;   // g_debtsPaid: per pass
bool g_divergedSaid = false, g_ownEndSaid = false, g_endSubscribed = false;
bool g_drainDone = false;      // the host's DecalDrainDone has been applied in this world
uint32_t g_drainDoneSeq = 0;   // the scan passes begun when it was: a pass that began after it has a larger number
// The sweep (SweepTick). The spill tick numbers each inbox entry it applies (BeginEntry), so a word's decal and the drain-done are
// ordered by their entries' numbers.
uint64_t g_entry = 0, g_doneEntry = 0;
uint32_t g_announceSeq = 0;    // the scan passes begun when this world was announced
uint32_t g_doneRows = 0, g_doneUnminted = 0, g_rowsApplied = 0;   // the drain-done's counts; the binds applied before it
bool g_armed = false;          // `grime: sweep armed` is said in this world
bool g_premise = false;        // a full pass that began after the sweep's floor has completed
bool g_doneBoundDrop = false;  // a waiting element or debt was dropped past the bound before the drain-done was applied
bool g_drainDamaged = false;   // a grime message that came ahead of the drain-done was dropped at the door
uint64_t g_seqAtDone = 0;      // g_seq when the drain-done was applied: an element made at or before it is a row of the drain
bool g_swept = false;
uint32_t g_sweepCandidates = 0, g_sweepDestroyed = 0;   // what the sweep's line said (the drills read them)
SweepEnd g_sweepEnd = SweepEnd::Swept;                  // why it destroyed what it did
ArmedHook g_armedHook = nullptr;                        // a drill's: said once per world, where `grime: sweep armed` is

// The dev rows of the grime twin drill, each a one-condition mutation at its seam, resolved once.
bool AskOff() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::grime_ask_off);
    return s;
}
bool BindClassOff() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::grime_bind_class_off);
    return s;
}
bool OrientOff() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::grime_orient_off);
    return s;
}
bool IndexLate() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::grime_client_index_late);
    return s;
}
bool SweepOff() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::grime_sweep_off);
    return s;
}
bool MakeIndexOff() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::grime_make_index_off);
    return s;
}
bool BirthIndexHold() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::grime_client_birth_index_hold);
    return s;
}

uint32_t BitsOf(float f) {
    uint32_t b;
    std::memcpy(&b, &f, sizeof(b));
    return b;
}

// The decal's dirt is set to the host's value unless it already reads it: the repaint is a reflected call, and a join on one save
// finds nearly every decal already holding the host's value.
void ApplyValue(void* decal, float value) {
    float cur = 0.f;
    if (G::ReadProcess(decal, cur) && std::fabs(value - cur) < coop::grime_sync::kProcessEps) return;
    G::WriteProcessAndApply(decal, value);
}

void SyncWorld() {
    const uint32_t now = ue_wrap::world_identity::Generation();
    if (now == g_world) return;
    g_world = now;
    g_elems.clear();
    g_byActor.clear();
    g_known.clear();
    g_unbound.clear();
    g_pendingAt.clear();
    g_debts.clear();
    g_pending = g_debtTotal = 0;
    g_binds = g_dropped = g_overBound = g_ownEnds = 0;
    g_divergedSaid = g_ownEndSaid = false;
    g_drainDone = false;
    g_drainDoneSeq = 0;
    g_entry = g_doneEntry = g_seqAtDone = 0;
    g_announceSeq = g_doneRows = g_doneUnminted = g_rowsApplied = 0;
    g_armed = g_premise = g_doneBoundDrop = g_drainDamaged = g_swept = false;
    g_sweepCandidates = g_sweepDestroyed = 0;
    g_sweepEnd = SweepEnd::Swept;
}

void Diverged(const char* why) {
    if (g_divergedSaid) return;
    g_divergedSaid = true;
    UE_LOGW("grime: diverged -- %s", why);
}

// A bound element's decal ended here and nothing of this lane ended it: its level streamed out, the world tore down, or the game
// destroyed it (the death seam's end, or a reference found null as the element is next written). Counted and said once.
void NoteOwnEnd() {
    ++g_ownEnds;
    if (g_ownEndSaid) return;
    g_ownEndSaid = true;
    UE_LOGI("grime: a bound decal ended here without the host's word -- its element is freed, no debt");
}

// Whether a decal turned `dot` from the host's beats the best so far: the nearest turn, or with grime_orient_off the farthest.
bool Closer(float dot, float best) { return OrientOff() ? (best < 0.f || dot < best) : dot > best; }

// The unbound decal at `key` whose orientation lies nearest `q` (the largest |dot|); with `twins` above one, only one turned the
// same way (|dot| of kSameTurn or more). Entries that ended or were taken are dropped as they are met.
void* NearestUnbound(const W::PlaceKey& key, const float q[4], uint8_t twins) {
    const auto it = g_unbound.find(key);
    if (it == g_unbound.end()) return nullptr;
    void* best = nullptr;
    float bestDot = -1.f;
    for (auto e = it->second.begin(); e != it->second.end();) {
        const auto k = g_known.find(*e);
        if (k == g_known.end() || k->second.bound || !k->second.ref.Is(*e)) {
            e = it->second.erase(e);
            continue;
        }
        const float dot = W::QuatAbsDot(q, k->second.q);
        if (Closer(dot, bestDot)) {
            bestDot = dot;
            best = *e;
        }
        ++e;
    }
    if (it->second.empty()) g_unbound.erase(it);
    return best && (twins <= 1 || bestDot >= kSameTurn || OrientOff()) ? best : nullptr;
}

// The dev red arm of the bind (grime_bind_class_off): the unbound decal nearest the place within 2 cm whatever its class, one
// of another class first.
void* NearestAnyClass(const W::PlaceKey& key) {
    constexpr float kNearCm = 2.f;
    const auto at = [](uint32_t bits) {
        float f;
        std::memcpy(&f, &bits, sizeof(f));
        return f;
    };
    void* best = nullptr;
    bool bestOther = false;
    float bestD2 = 0.f;
    for (const auto& kv : g_unbound) {
        const float dx = at(kv.first.x) - at(key.x), dy = at(kv.first.y) - at(key.y), dz = at(kv.first.z) - at(key.z);
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > kNearCm * kNearCm) continue;
        const bool other = kv.first.cls != key.cls;
        for (void* const d : kv.second) {
            const auto k = g_known.find(d);
            if (k == g_known.end() || k->second.bound || !k->second.ref.Is(d)) continue;
            if (!best || (other && !bestOther) || (other == bestOther && d2 < bestD2)) {
                best = d;
                bestOther = other;
                bestD2 = d2;
            }
        }
    }
    return best;
}

// An unbound decal leaves the index, and its place's entry when it empties.
void Unindex(void* decal, const W::PlaceKey& key) {
    const auto u = g_unbound.find(key);
    if (u == g_unbound.end()) return;
    u->second.erase(std::remove(u->second.begin(), u->second.end(), decal), u->second.end());
    if (u->second.empty()) g_unbound.erase(u);   // a place with no unbound decal left holds no entry
}

void ForgetPending(uint16_t eid, const W::PlaceKey& key) {
    const auto it = g_pendingAt.find(key);
    if (it == g_pendingAt.end()) return;
    it->second.erase(std::remove(it->second.begin(), it->second.end(), eid), it->second.end());
    if (it->second.empty()) g_pendingAt.erase(it);
}

// The element takes `decal`: the host's value is written, and the decal leaves the unbound index.
void BindTo(uint16_t eid, void* decal) {
    Elem& e = g_elems[eid];
    if (!e.Bound()) {
        ForgetPending(eid, e.key);
        --g_pending;
    }
    e.actor.Set(decal);
    g_byActor[decal] = eid;
    // The index holds a decal under the decal's own place: with grime_bind_class_off the element's key is another class's.
    const auto k = g_known.find(decal);
    if (k != g_known.end()) {
        k->second.bound = true;
        Unindex(decal, k->second.key);
    }
    ApplyValue(decal, e.value);
}

void MakePending(uint16_t eid) {
    Elem& e = g_elems[eid];
    e.actor.Reset();
    e.seq = ++g_seq;
    g_pendingAt[e.key].push_back(eid);
    ++g_pending;
}

// The waiting element at a decal's place that the decal suits best, if any suits: with twins above one, one turned the same way.
bool TakePending(void* decal, const Known& k) {
    const auto it = g_pendingAt.find(k.key);
    if (it == g_pendingAt.end()) return false;
    uint16_t best = 0;
    float bestDot = -1.f;
    for (const uint16_t eid : it->second) {
        const Elem& e = g_elems[eid];
        const float dot = W::QuatAbsDot(e.q, k.q);
        if (!OrientOff() && e.twins > 1 && dot < kSameTurn) continue;
        if (Closer(dot, bestDot)) {
            bestDot = dot;
            best = eid;
        }
    }
    if (bestDot < 0.f) return false;
    BindTo(best, decal);
    return true;
}

// The oldest element still waiting or debt is dropped, counted and said (the first time).
void DropOldest() {
    uint64_t oldest = UINT64_MAX;
    uint16_t pendingEid = 0;
    bool havePending = false;
    for (const auto& kv : g_elems)
        if (!kv.second.Bound() && kv.second.seq < oldest) {
            oldest = kv.second.seq;
            pendingEid = kv.first;
            havePending = true;
        }
    const W::PlaceKey* debtKey = nullptr;
    for (const auto& kv : g_debts)
        if (kv.second.seq < oldest) {
            oldest = kv.second.seq;
            debtKey = &kv.first;
            havePending = false;
        }
    ++g_overBound;
    Diverged("the elements still waiting for a decal and the debts passed their bound; the oldest is dropped");
    if (debtKey) {
        const auto d = g_debts.find(*debtKey);
        --g_debtTotal;
        if (--d->second.count == 0) g_debts.erase(d);
    } else if (havePending) {
        ForgetPending(pendingEid, g_elems[pendingEid].key);
        --g_pending;
        g_elems.erase(pendingEid);
    }
}

void EnforceBound() {
    while (g_pending + g_debtTotal > kBound) DropOldest();
}

// The host ended an element that had no decal here yet: the decal this copy holds for it may still enter the index, so a debt at
// its place waits for it. Divergence from MTA, whose client drops a remove for an id it does not hold, silently (CPacketHandler.cpp:
// 4298 Packet_EntityRemove, GetElement null): there the client holds nothing the server did not send, and here it holds a copy of
// the save's decal that the hub has not indexed yet.
void AddDebt(const W::PlaceKey& key) {
    Debt& d = g_debts[key];
    ++d.count;
    d.seq = ++g_seq;
    ++g_debtTotal;
    EnforceBound();
}

// A decal enters the lane's index: a waiting element at its place takes it, else a debt at its place is paid by it (a decal the
// hub adds that no word's make or claim added, and no element holds), else it waits unbound. `found` carries the place the hub's
// slice read; a decal the lane meets any other way (a word's) is read now.
void Admit(void* decal, bool fromHub, const coop::grime_sync::FoundDecal* found) {
    const auto known = g_known.find(decal);
    if (known != g_known.end() && known->second.ref.Is(decal)) return;   // already met: not new
    coop::grime_sync::FoundDecal here;
    if (!found || !found->named) {
        if (!coop::grime_sync::NamePlace(decal, here)) return;
        found = &here;
    }
    Known k;
    k.key = found->key;
    std::memcpy(k.q, found->q, sizeof(k.q));
    W::NormalizeQuat(k.q);
    k.ref.Set(decal);
    g_known.insert_or_assign(decal, k);
    if (TakePending(decal, k)) return;
    if (fromHub) {
        const auto d = g_debts.find(k.key);
        if (d != g_debts.end() && d->second.count > 0) {
            --g_debtTotal;
            if (--d->second.count == 0) g_debts.erase(d);
            g_known.erase(decal);
            const coop::grime_judge::AllowDestroy allow;   // this lane's own destroy of the decal the host ended
            E::DestroyActor(decal);
            ++g_debtsPaid;
            return;
        }
    }
    g_unbound[k.key].push_back(decal);
}

// A bound element ends or is freed. `offer`: its decal stays and returns to the unbound index (a reissued id), at once offered to
// the elements waiting at its place.
void FreeElem(uint16_t eid, bool offer) {
    const auto it = g_elems.find(eid);
    if (it == g_elems.end()) return;
    void* const decal = it->second.actor.Raw();   // the maps' identity; the offer below is written through g_known's ref, after Is
    const W::PlaceKey key = it->second.key;
    bool ours = false;
    if (decal) {
        // The address may have been reused: a decal that ended with its end record dropped leaves the address to a new decal that
        // another element holds now. The maps are cleared, and the decal offered, only while they still name this element.
        const auto b = g_byActor.find(decal);
        ours = b != g_byActor.end() && b->second == eid;
        if (ours) {
            g_byActor.erase(b);
            const auto k = g_known.find(decal);
            if (k != g_known.end()) k->second.bound = false;
        }
    } else {
        ForgetPending(eid, key);
        --g_pending;
    }
    g_elems.erase(it);
    if (!ours || !offer) return;
    const auto k = g_known.find(decal);
    if (k == g_known.end() || !k->second.ref.Is(decal)) return;
    if (!TakePending(decal, k->second)) g_unbound[k->second.key].push_back(decal);
}

// A bound decal's end of play that this lane did not cause: its level streamed out, or the world tore down.
void OnDecalEnd(const DS::ActorEnd& end) {
    const auto known = g_known.find(end.actor);
    if (known != g_known.end()) {
        if (!known->second.bound) Unindex(end.actor, known->second.key);   // an unbound decal that ended leaves the index at once
        g_known.erase(known);
    }
    const auto b = g_byActor.find(end.actor);
    if (b == g_byActor.end()) return;
    NoteOwnEnd();
    FreeElem(b->second, false);
}

}  // namespace

void Install(coop::net::Session* session) { g_session = session; }

void Tick() {
    if (!g_session || g_session->role() != N::Role::Client) return;
    SyncWorld();
    if (!g_endSubscribed && DS::Install()) g_endSubscribed = DS::SubscribeClass(L"grime_C", &OnDecalEnd);
    // The hub, settled, runs a full pass only every tenth: ask for one as this world is announced, so every decal this copy holds
    // is met soon after the host's rows begin.
    // The sweep's premise is the full pass that begins after this moment (SweepTick).
    if (g_announcedWorld != g_world && coop::net_pump::HasAnnouncedWorldReady()) {
        g_announcedWorld = g_world;
        g_announceSeq = coop::grime_sync::PassBeginSeq();
        g_armed = true;
        coop::element::scan_hub::RequestFullPass();
        UE_LOGI("grime: sweep armed");
        if (g_armedHook) g_armedHook();
    }
}

void OnPass(const std::vector<coop::grime_sync::FoundDecal>& found, bool isFull) {
    if (!g_session || g_session->role() != N::Role::Client) return;
    SyncWorld();
    if (IndexLate() && !g_drainDone) return;   // the staging row: the hub adds nothing until the drain is applied
    g_debtsPaid = 0;
    // The staging row of the join arms: from the arming the hub adds nothing, so a word's own insertion is the only way in.
    if (!(BirthIndexHold() && g_armed))
        for (const coop::grime_sync::FoundDecal& f : found)
            if (void* const decal = f.ref.Get()) Admit(decal, /*fromHub=*/true, &f);
    // One line for the pass, not one per decal: a stale-fallback join can owe hundreds.
    if (g_debtsPaid > 0)
        UE_LOGI("grime: %u decal(s) the host ended were destroyed here as the pass first met them", g_debtsPaid);
    if (!isFull) return;
    // The pass that is completing is the one begun last (the hub runs one at a time). With grime_client_index_late the floor is the
    // moment the hold lifted, as the pass the staging row asks for is the one that adds the decals.
    if (g_armed && coop::grime_sync::PassBeginSeq() > (IndexLate() ? g_drainDoneSeq : g_announceSeq)) g_premise = true;
    for (auto it = g_known.begin(); it != g_known.end();) it = it->second.ref.Alive() ? std::next(it) : g_known.erase(it);
}

void OnWordDecal(void* decal) {
    if (!g_session || g_session->role() != N::Role::Client || !decal || !G::IsGrime(decal)) return;
    SyncWorld();
    if (MakeIndexOff()) return;   // the red of mid_join_born: a word's decal never enters the index
    Admit(decal, /*fromHub=*/false, nullptr);
    // A word's decal is stamped with its entry's number, a claim of a decal the hub already met too: the sweep takes it as a
    // candidate only when the word came ahead of the drain-done.
    const auto k = g_known.find(decal);
    if (k != g_known.end() && !k->second.bound && k->second.ref.Is(decal)) k->second.wordEntry = g_entry;
}

bool Knows(void* decal) {
    SyncWorld();
    const auto k = g_known.find(decal);
    return k != g_known.end() && k->second.ref.Is(decal);
}

bool IsBound(void* actor) {
    const auto b = actor ? g_byActor.find(actor) : g_byActor.end();
    if (b == g_byActor.end()) return false;
    const auto e = g_elems.find(b->second);
    return e != g_elems.end() && e->second.actor.Is(actor);   // an address a dead bound decal left is no bind of a new decal
}

void* ActorOf(uint16_t eid) {
    const auto it = g_elems.find(eid);
    return it == g_elems.end() ? nullptr : it->second.actor.Get();
}

void ApplyBind(const N::DecalBindPayload& b) {
    SyncWorld();
    if (!g_drainDone) ++g_rowsApplied;   // every bind ahead of the drain-done is a row of the drain (a draining slot gets no live bind)
    const W::PlaceKey key{b.clsHash, BitsOf(b.loc[0]), BitsOf(b.loc[1]), BitsOf(b.loc[2])};
    float q[4];
    W::UnpackQuat(b.q, q);
    const auto held = g_elems.find(b.eid);
    if (held != g_elems.end()) {
        Elem& e = held->second;
        if (e.gen == b.gen && e.key == key) {   // the same element told again: its value, written
            e.value = b.value;
            if (!e.Bound()) return;
            if (void* const decal = e.actor.Get()) {
                ApplyValue(decal, e.value);
                return;
            }
            NoteOwnEnd();   // its decal is gone and no end was seen: the element is freed, and made again from this row
            FreeElem(b.eid, /*offer=*/false);
        } else {
            FreeElem(b.eid, /*offer=*/true);   // a reissue: the id names another decal now
        }
    }
    Elem e;
    e.gen = b.gen;
    e.key = key;
    std::memcpy(e.q, q, sizeof(q));
    e.twins = b.twins;
    e.value = b.value;
    g_elems[b.eid] = e;
    ++g_binds;
    MakePending(b.eid);   // the element waits until a decal takes it, so BindTo has one rule
    if (void* const decal = BindClassOff() ? NearestAnyClass(key) : NearestUnbound(key, q, b.twins)) BindTo(b.eid, decal);
    EnforceBound();
}

void ApplyChange(const N::GrimeChange& c) {
    SyncWorld();
    const auto it = g_elems.find(c.eid);
    if (it == g_elems.end() || it->second.gen != c.gen) {   // no bind of it, or another life of its id: it never creates state
        ++g_dropped;
        return;
    }
    Elem& e = it->second;
    if (c.op == N::grime_op::kEnd) {
        void* const decal = e.actor.Get();
        const W::PlaceKey key = e.key;
        const bool pending = !e.Bound();
        FreeElem(c.eid, false);
        if (pending) AddDebt(key);
        if (!decal) return;
        g_known.erase(decal);
        if (coop::decal_end_tally::Armed()) {
            ue_wrap::FVector at{};
            E::TryGetActorLocation(decal, at);
            coop::decal_end_tally::Note(coop::decal_end_tally::Lane::GrimeApplied, R::ClassNameOf(decal), at);
        }
        const coop::grime_judge::AllowDestroy allow;   // the host's end, applied here
        E::DestroyActor(decal);
        return;
    }
    e.value = c.value;   // kFall and kAnswer: the host's value; a waiting element holds it for its bind
    if (!e.Bound()) return;
    if (void* const decal = e.actor.Get()) {
        ApplyValue(decal, e.value);
        return;
    }
    NoteOwnEnd();   // the decal is gone and no end was seen: the element is freed, with no debt (the host did not end it)
    FreeElem(c.eid, /*offer=*/false);
}

void ApplyDrainDone(const N::DecalDrainDonePayload& d) {
    SyncWorld();
    UE_LOGI("grime: drain-done rows=%u binds=%u unminted=%u pending=%zu", static_cast<unsigned>(d.rows), g_binds,
            static_cast<unsigned>(d.unminted), g_pending);
    g_drainDone = true;
    g_drainDoneSeq = coop::grime_sync::PassBeginSeq();
    g_doneEntry = g_entry;
    g_seqAtDone = g_seq;
    g_doneRows = d.rows;
    g_doneUnminted = d.unminted;
    g_doneBoundDrop = g_overBound > 0;
    if (IndexLate()) coop::element::scan_hub::RequestFullPass();   // the hub adds the decals it held back at its next pass
}

void BeginEntry() {
    SyncWorld();
    ++g_entry;
}

namespace {

// The decals no element took and the host cannot have kept: those the hub added, and those a word made or claimed ahead of the
// drain-done (a word after it is a live birth, whose bind may be in the next batch).
void Candidates(std::vector<void*>& out) {
    for (const auto& kv : g_unbound)
        for (void* const d : kv.second) {
            const auto k = g_known.find(d);
            if (k == g_known.end() || k->second.bound || !k->second.ref.Is(d)) continue;
            if (k->second.wordEntry != 0 && k->second.wordEntry >= g_doneEntry) continue;
            out.push_back(d);
        }
}

size_t DestroyCandidates(const std::vector<void*>& list) {
    size_t destroyed = 0;
    for (void* const d : list) {
        const auto k = g_known.find(d);
        if (k == g_known.end() || !k->second.ref.Is(d)) continue;   // it ended since the list was made
        Unindex(d, k->second.key);
        g_known.erase(k);
        const coop::grime_judge::AllowDestroy allow;   // this lane's own destroy of a decal the host does not hold
        E::DestroyActor(d);
        ++destroyed;
    }
    return destroyed;
}

}  // namespace

void SweepTick() {
    if (!g_session || g_session->role() != N::Role::Client) return;
    SyncWorld();   // first: a world change clears the flags below, and a stale world's pass must not latch the new one's sweep
    if (g_swept || !g_drainDone || !g_premise) return;
    g_swept = true;
    std::vector<void*> list;
    Candidates(list);
    // The valve counts the drain's own rows still waiting: an element a live bind made after the drain-done is not one.
    size_t pending = 0;
    for (const auto& kv : g_elems)
        if (!kv.second.Bound() && kv.second.seq <= g_seqAtDone) ++pending;
    // Unmeasured: the drain could not be counted whole (the host or the link lost something). Mismatch: it arrived and its rows do not
    // fit this copy (a row refused here, or most rows found no decal): the drills FAIL on it.
    const char* incomplete = nullptr;
    g_sweepEnd = SweepEnd::Unmeasured;
    if (g_doneUnminted > 0) incomplete = "the host could not give every decal an element";
    else if (g_drainDamaged) incomplete = "a grime message of the drain was dropped at the door";
    else if (g_doneBoundDrop) incomplete = "a waiting element or debt was dropped past its bound during the drain";
    else if (g_rowsApplied != g_doneRows) {
        incomplete = "the rows applied here are not the rows the host sent";
        g_sweepEnd = SweepEnd::Mismatch;
    }
    size_t destroyed = 0;
    if (incomplete) {
        UE_LOGW("grime: no sweep -- the drain is incomplete: %s", incomplete);
    } else if (pending * 2 > g_doneRows) {
        // A defect detector: when most of the drain's rows found no decal, the bind key is broken and a sweep would destroy the
        // world. A stale-fallback join has many candidates and few pending rows, so it sweeps.
        g_sweepEnd = SweepEnd::Mismatch;
        UE_LOGW("grime: bind key mismatch, %zu of %u rows pending", pending, static_cast<unsigned>(g_doneRows));
    } else if (SweepOff()) {
        g_sweepEnd = SweepEnd::Off;
    } else {
        g_sweepEnd = SweepEnd::Swept;
        destroyed = DestroyCandidates(list);
    }
    UE_LOGI("grime: sweep drain=%u pending=%zu candidates=%zu destroyed=%zu%s", static_cast<unsigned>(g_doneRows), pending, list.size(),
            destroyed, SweepOff() ? " (off)" : "");
    g_sweepCandidates = static_cast<uint32_t>(list.size());
    g_sweepDestroyed = static_cast<uint32_t>(destroyed);
}

bool SweepDone(uint32_t& candidates, uint32_t& destroyed, SweepEnd& end) {
    if (!g_swept) return false;
    candidates = g_sweepCandidates;
    destroyed = g_sweepDestroyed;
    end = g_sweepEnd;
    return true;
}

void SetArmedHook(ArmedHook hook) {
    g_armedHook = hook;
    SyncWorld();
    if (hook && g_armed) hook();   // armed before the drill registered: told at once
}

bool DrainDoneApplied(uint32_t& passBeginSeq) {
    if (!g_drainDone) return false;
    passBeginSeq = g_drainDoneSeq;
    return true;
}

void OnInboxDrop(bool afterDrainDone) {
    SyncWorld();
    ++g_dropped;
    // A row or a change of the drain may be the one lost, when the message came ahead of the drain-done: the sweep would destroy what
    // it names. One that came after the drain-done's own entry is a live message, not the drain's.
    if (!afterDrainDone && !g_drainDone) g_drainDamaged = true;
    Diverged("a grime message was dropped at the door: the decal inbox was full");
}

void OnLocalFall(void* decal, float process) {
    const auto b = g_byActor.find(decal);
    if (b == g_byActor.end() || !g_session) return;
    const auto held = g_elems.find(b->second);
    if (held == g_elems.end() || !held->second.actor.Is(decal)) return;
    Elem& e = held->second;
    if (process >= e.value - coop::grime_sync::kProcessEps) return;
    e.value = process;
    const N::GrimeChange ask{b->second, N::grime_op::kAsk, e.gen, process};
    // A refused send (the link is down or its backlog full) leaves this copy lowered and the host unasked: counted and said once.
    if (!AskOff() && !g_session->SendReliable(N::ReliableKind::GrimeState, &ask, sizeof(ask))) {
        ++g_dropped;
        Diverged("a client's ask was refused by the link, so the host never hears that fall");
    }
}

}  // namespace coop::grime_decal_client

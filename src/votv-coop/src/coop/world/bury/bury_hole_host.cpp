// coop/world/bury/bury_hole_host.cpp -- see coop/world/bury/bury_hole_host.h.

#include "coop/world/bury/bury_hole_host.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/death_seam.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/dirthole_hole.h"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace coop::bury_hole_host {
namespace {

namespace N  = coop::net;
namespace H  = ue_wrap::dirthole_hole;
namespace DS = coop::element::death_seam;
namespace sg = ue_wrap::script_gate;
namespace E  = ue_wrap::engine;

// Rows per net-pump tick: the mounds' pace, so a join's holes never cost a frame its stall.
constexpr size_t kRowsPerTick = 100;
// A hole's life in the game (dirthole's InitialLifeSpan): a copy's remaining life is this less the age the row carries.
constexpr float kLifeSeconds = 300.f;

// The same row the client's choke refuses, watched on a host for what it makes: a POST, after the reveal ran.
UE_FACT_FN(kRowBegin, "bury", L"dirthole_C", L"ReceiveBeginPlay", Declared);
constexpr int kTagBegin = 0x42524850;  // 'BRHP'

enum class State : uint8_t { Off, Draining, Live };
enum class PendKind : uint8_t { Birth, Gone };
struct Pend {
    PendKind kind;
    uint32_t id;
};

// What one slot holds: where it is in its hole drain, the ids it was sent a row for (so an end is told only for an id it can bind), and
// what happened to holes since its drain's snapshot.
struct Slot {
    State state = State::Off;
    std::vector<uint32_t> queue;   // the snapshot's ids
    size_t head = 0;
    std::vector<Pend> pending;
    std::unordered_set<uint32_t> sent;
    uint32_t rows = 0, ticks = 0;
    uint64_t edgeMs = 0;
};

struct Entry {
    ue_wrap::CachedObjRef ref;
    int32_t serial = 0;   // the actor's object-slot serial at the meeting: an end of another life at that address does not match it
    H::Hole hole;
    uint64_t bornMs = 0;
};

coop::net::Session* g_session = nullptr;
Slot g_slots[N::kMaxPeers];
std::unordered_map<uint32_t, Entry> g_byId;
std::unordered_map<void*, uint32_t> g_byActor;   // an address as an identity; the entry's ref says whether it is still the actor
// A lane-local u32 per hole, never reused in a session (the mounds' ids are a space of their own: the ops tell them apart).
uint32_t g_nextId = 1;
uint32_t g_world = 0;
// The POST watch on a hole's BeginPlay: pending until asked, registered, or refused by the gate's full table (final, said once). It is
// live once the engine's name resolved into the table, and dead for good when it settled without that.
enum class Reg : uint8_t { Pending, Registered, Refused };
Reg g_reg = Reg::Pending;
bool g_live = false, g_liveSaid = false;
bool g_adopted = false;   // the walk of the holes that stood before the watch ran, once this hosted session
bool g_endSubscribed = false;
uint64_t g_endAskedSet = ~0ull;   // the class-set version the end seam's subscription was last asked at
DrainHook g_drainHook = nullptr;   // the bury drill's (SetDrainHook)
bool g_rowDropped = false;         // the red arm dropped its one row

// The dev row of the bury drill's join arm, resolved once.
bool HoleDrainOff() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::bury_hole_drain_off);
    return s;
}
uint32_t g_born = 0, g_ended = 0, g_children = 0, g_unread = 0;

bool SlotOk(int slot) { return slot >= 1 && slot < static_cast<int>(N::kMaxPeers); }
bool OnHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }

void Drop(int slot, const char* why) {
    g_slots[slot] = Slot{};
    UE_LOGW("bury: slot %d holds no hole rows now -- %s", slot, why);
}

// The host's world changed: what was met, queued and sent belongs to the old world.
void SyncWorld() {
    const uint32_t gen = ue_wrap::world_identity::Generation();
    if (gen == g_world) return;
    g_world = gen;
    g_byId.clear();
    g_byActor.clear();
    for (Slot& sl : g_slots) sl = Slot{};
}

// One hole's row to `slot`, built from the hole as it was minted and its age now. False when the send was refused.
bool SendBorn(int slot, uint32_t id) {
    const auto it = g_byId.find(id);
    if (it == g_byId.end()) return true;   // ended since: nothing to say
    const Entry& e = it->second;
    N::BuryHoleBornPayload p{};
    p.op = N::bury_op::kHoleBorn;
    p.id = id;
    p.cls = static_cast<uint8_t>(e.hole.cls);
    p.matType = static_cast<uint8_t>(e.hole.matType >= 0 && e.hole.matType < N::kBuryMatTypeCount ? e.hole.matType : 0);
    p.place[0] = e.hole.at.X;
    p.place[1] = e.hole.at.Y;
    p.place[2] = e.hole.at.Z;
    p.rot[0] = e.hole.rot.Pitch;
    p.rot[1] = e.hole.rot.Yaw;
    p.rot[2] = e.hole.rot.Roll;
    p.scale[0] = e.hole.scale.X;
    p.scale[1] = e.hole.scale.Y;
    p.scale[2] = e.hole.scale.Z;
    const float age = static_cast<float>(N::NowMs() - e.bornMs) / 1000.f;
    p.age = std::min(std::max(age, 0.f), kLifeSeconds);
    return g_session->SendReliableToSlot(slot, N::ReliableKind::BuryState, &p, sizeof(p));
}

bool SendGone(int slot, uint32_t id) {
    N::BuryIdPayload p{N::bury_op::kHoleGone, id};
    return g_session->SendReliableToSlot(slot, N::ReliableKind::BuryState, &p, sizeof(p));
}

// A birth or an end reaches the slots: at once where LIVE, queued where DRAINING. A row is sent once per slot.
void Announce(PendKind kind, uint32_t id) {
    for (int slot = 1; slot < static_cast<int>(N::kMaxPeers); ++slot) {
        Slot& sl = g_slots[slot];
        if (sl.state == State::Off) continue;
        if (!g_session->IsSlotWorldReady(slot)) { Drop(slot, "it is not world-ready"); continue; }
        if (sl.state == State::Draining) { sl.pending.push_back({kind, id}); continue; }
        if (kind == PendKind::Birth) {
            if (sl.sent.count(id)) continue;
            if (!SendBorn(slot, id)) { Drop(slot, "a hole row was refused"); continue; }
            sl.sent.insert(id);
            ++sl.rows;
        } else {
            if (!sl.sent.count(id)) continue;   // the slot never held this id
            if (!SendGone(slot, id)) { Drop(slot, "a hole end was refused"); continue; }
            sl.sent.erase(id);
        }
    }
}

// A hole the host's world holds is named and told. A susDirtHole's child is not told (the fixture lane owns it), and a hole whose owner
// does not read is not told either, since it cannot be proved not to be one. A hole met again is left as it is; a hole met at an
// address where another one stood, whose end was not heard yet, ends that one first.
void Meet(void* hole) {
    bool readable = false;
    const bool child = E::IsChildActor(hole, readable);
    if (child || !readable) {
        ++g_children;
        return;
    }
    const auto known = g_byActor.find(hole);
    if (known != g_byActor.end()) {
        const auto old = g_byId.find(known->second);
        if (old != g_byId.end() && old->second.ref.Raw() == hole && old->second.ref.Alive()) return;   // the same hole again
        if (old != g_byId.end()) {
            ++g_ended;
            Announce(PendKind::Gone, known->second);   // the slots that were sent the old hole hear its end before the new one's row
            g_byId.erase(old);
        }
        g_byActor.erase(known);
    }
    Entry e;
    if (!H::Read(hole, e.hole)) {
        if (g_unread++ == 0) UE_LOGW("bury: a host hole's fields do not read: it is not told to any client (counted, said once)");
        return;
    }
    e.ref.Set(hole);
    e.serial = ue_wrap::reflection::SlotSerial(e.ref.Idx());
    e.bornMs = N::NowMs();
    const uint32_t id = g_nextId++;
    g_byId[id] = e;
    g_byActor[hole] = id;
    ++g_born;
    Announce(PendKind::Birth, id);
}

// A hole's BeginPlay has run, on the host: its reveal is done, and the hole is named and told.
void OnBeginPost(const sg::Call& call) {
    if (!OnHost() || !call.object) return;
    SyncWorld();
    Meet(call.object);
}

// The holes that stood before the watch went live (one dug in solo play before the session opened has up to its 300 s left) never ran a
// BeginPlay the watch saw: the world's living holes are walked once, as the watch goes live, and named. A hole's age is not read, so a
// copy is aged from this meeting; its end still comes from the end seam as HoleGone. The walk leaves out the holes it does not find, so
// the object index is drained whole first (object_index.h: DrainAll answers a miss, never a tick) and the walk waits, tick by tick,
// while the index is unseeded or trails a load. True once it ran.
bool AdoptLiving() {
    namespace OI = ue_wrap::object_index;
    if (OI::DrainAll() == SIZE_MAX || !OI::IsSeeded() || OI::Backlog() != 0) return false;
    std::vector<void*> holes;
    H::LiveHoles(holes);
    const uint32_t before = g_born;
    for (void* hole : holes) Meet(hole);
    UE_LOGI("bury: the host's hole watch is live; %zu hole(s) stand in the world, %u of them named now", holes.size(), g_born - before);
    return true;
}

// The watch's own state, once: live (the engine's name resolved into the gate's table) or dead for good. The live-hole walk follows the
// live line and is asked again each tick until it has run.
void CheckWatch() {
    if (g_reg != Reg::Registered) return;
    if (g_live && !g_adopted) g_adopted = AdoptLiving();
    if (g_liveSaid) return;
    if (sg::NameWatchLive(kRowBegin, kTagBegin)) {
        g_liveSaid = g_live = true;
        UE_LOGI("bury: the host's hole gate is live: a hole's BeginPlay");
        g_adopted = AdoptLiving();
    } else if (sg::NameWatchSettled(kRowBegin, kTagBegin)) {   // dead for good: its name resolved into a full table, or the class has no such body
        g_liveSaid = true;
        UE_LOGE("bury: the host's hole gate is dead (resolved into a full table, or dirthole_C declares no ReceiveBeginPlay) -- the host tells no "
                "hole to any client");
    }
}

// A hole ended: told to the slots that were sent its row, and forgotten.
void OnHoleEnd(const DS::ActorEnd& end) {
    if (!OnHost()) return;
    const auto at = g_byActor.find(end.actor);
    if (at == g_byActor.end()) return;
    const uint32_t id = at->second;
    const auto e = g_byId.find(id);
    const bool sameActor = e != g_byId.end() && e->second.ref.Raw() == end.actor;
    // An end carries the slot's serial: one of another life at this address is not this hole's. A serial never drawn (0) matches.
    if (sameActor && end.actorSerial != 0 && e->second.serial != 0 && end.actorSerial != e->second.serial) return;
    g_byActor.erase(at);
    if (!sameActor) return;
    g_byId.erase(e);
    ++g_ended;
    Announce(PendKind::Gone, id);
}

// One slot's drain: up to kRowsPerTick ids of its snapshot, then what happened since, then the drain-done and LIVE.
void DrainSlot(int slot) {
    Slot& sl = g_slots[slot];
    if (!g_session->IsSlotWorldReady(slot)) return Drop(slot, "it is not world-ready");
    ++sl.ticks;
    size_t n = 0;
    while (n < kRowsPerTick && sl.head < sl.queue.size()) {
        const uint32_t id = sl.queue[sl.head++];
        ++n;
        if (sl.sent.count(id) || !g_byId.count(id)) continue;
        if (HoleDrainOff() && !g_rowDropped) {   // the red arm: the first row of the first drain is never sent
            g_rowDropped = true;
            UE_LOGI("bury: the hole drain of slot %d drops the row of hole id %u (bury_hole_drain_off)", slot, id);
            continue;
        }
        if (!SendBorn(slot, id)) return Drop(slot, "a hole row was refused");
        sl.sent.insert(id);
        ++sl.rows;
    }
    if (sl.head < sl.queue.size()) return;
    if (g_drainHook) {
        std::vector<uint32_t> owed = sl.queue;
        for (const Pend& p : sl.pending)
            if (p.kind == PendKind::Birth) owed.push_back(p.id);
        g_drainHook(slot, owed);
    }
    sl.queue.clear();
    sl.head = 0;
    for (const Pend& p : sl.pending) {
        if (p.kind == PendKind::Birth) {
            if (sl.sent.count(p.id) || !g_byId.count(p.id)) continue;
            if (!SendBorn(slot, p.id)) return Drop(slot, "a hole row was refused");
            sl.sent.insert(p.id);
            ++sl.rows;
        } else if (sl.sent.count(p.id)) {
            if (!SendGone(slot, p.id)) return Drop(slot, "a hole end was refused");
            sl.sent.erase(p.id);
        }
    }
    sl.pending.clear();
    N::BuryDrainDonePayload done{N::bury_op::kHoleDrainDone, sl.rows};
    if (!g_session->SendReliableToSlot(slot, N::ReliableKind::BuryState, &done, sizeof(done)))
        return Drop(slot, "the hole drain-done was refused");
    UE_LOGI("bury: hole drain-done slot=%d rows=%u ticks=%u ms=%llu", slot, sl.rows, sl.ticks,
            static_cast<unsigned long long>(N::NowMs() - sl.edgeMs));
    sl.state = State::Live;
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session = session;
    if (session && session->role() == N::Role::Host) {
        if (g_reg != Reg::Pending) return;
        if (sg::WatchName(kRowBegin, kTagBegin, nullptr, &OnBeginPost)) {
            g_reg = Reg::Registered;
            return;
        }
        g_reg = Reg::Refused;   // a full gate table is final: not asked again, said once
        UE_LOGE("bury: the script-body gate refused the watch on '%ls' of '%ls' -- for the rest of this process the host tells no hole to any "
                "client", kRowBegin.Name(), kRowBegin.Class());
    } else if (g_reg == Reg::Registered) {   // a process that joins after it hosted: its client has no use for the host's row
        sg::UnwatchName(kRowBegin, kTagBegin, nullptr, &OnBeginPost);
        g_reg = Reg::Pending;
        g_live = g_liveSaid = g_adopted = false;
    }
}

void Tick() {
    if (!OnHost()) return;
    SyncWorld();
    CheckWatch();
    // The end seam's subscription is asked again only when the class set moved (the name may resolve with a class's first instance), and a
    // table that is full is therefore warned of once per such move, never once per tick.
    if (!g_endSubscribed && DS::Install()) {
        const uint64_t set = ue_wrap::object_index::ClassSetVersion();
        if (set != g_endAskedSet) {
            g_endAskedSet = set;
            g_endSubscribed = DS::SubscribeClass(L"dirthole_C", &OnHoleEnd);
        }
    }
    for (int slot = 1; slot < static_cast<int>(N::kMaxPeers); ++slot)
        if (g_slots[slot].state == State::Draining) DrainSlot(slot);
}

void OnMoundsLive(int slot) {
    if (!OnHost() || !SlotOk(slot)) return;
    SyncWorld();
    Slot& sl = g_slots[slot];
    sl = Slot{};
    sl.state = State::Draining;
    sl.edgeMs = N::NowMs();
    for (const auto& kv : g_byId)
        if (kv.second.ref.Alive()) sl.queue.push_back(kv.first);
    std::sort(sl.queue.begin(), sl.queue.end());   // the order ids were minted in
    UE_LOGI("bury: slot %d's mounds are told -- %zu hole(s) queued for its drain", slot, sl.queue.size());
}

void OnResetEdge(int slot) {
    if (SlotOk(slot)) g_slots[slot] = Slot{};
}

void OnPeerLeft(int slot) {
    if (SlotOk(slot)) g_slots[slot] = Slot{};
}

void OnDisconnect() {
    if (g_born != 0 || g_ended != 0)
        UE_LOGI("bury: this session the host told %u hole(s) born and %u ended; %u susDirtHole child or unreadable owner(s) not told, %u that did not read",
                g_born, g_ended, g_children, g_unread);
    g_born = g_ended = g_children = g_unread = 0;
    g_live = g_liveSaid = g_adopted = false;   // the next hosted session names the holes that stand by then
}

bool WatchLive() { return g_live; }

void SetDrainHook(DrainHook hook) { g_drainHook = hook; }

void* ActorOfId(uint32_t id) {
    const auto it = g_byId.find(id);
    return it == g_byId.end() ? nullptr : it->second.ref.Get();
}

bool HoleOfId(uint32_t id, ue_wrap::dirthole_hole::Hole& out) {
    const auto it = g_byId.find(id);
    if (it == g_byId.end() || !it->second.ref.Alive()) return false;
    out = it->second.hole;
    return true;
}

}  // namespace coop::bury_hole_host

// coop/world/bury/bury_host.cpp -- see coop/world/bury/bury_host.h.

#include "coop/world/bury/bury_host.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/death_seam.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/host_spawn_watcher.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/dirthole_item.h"

#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace coop::bury_host {
namespace {

namespace N  = coop::net;
namespace D  = ue_wrap::dirthole_item;
namespace DS = coop::element::death_seam;
namespace sg = ue_wrap::script_gate;

// Rows per net-pump tick: grime_decal_drain's pace, so a join's mounds never cost a frame its stall.
constexpr size_t kRowsPerTick = 100;

enum class State : uint8_t { Off, Draining, Live };
enum class PendKind : uint8_t { Birth, Gone, Pulled };
struct Pend {
    PendKind kind;
    uint32_t id;
};

// What one slot holds: where it is in its drain, the ids it was sent a row for (so an end or pull-out is told only for an id it
// can bind), and what happened to mounds since its drain's snapshot.
struct Slot {
    State state = State::Off;
    std::vector<uint32_t> queue;   // the snapshot's ids, in the list's order
    size_t head = 0;
    std::vector<Pend> pending;
    std::unordered_set<uint32_t> sent;
    uint32_t rows = 0, bytes = 0, ticks = 0;
    uint64_t edgeMs = 0;
};

struct Entry {
    ue_wrap::CachedObjRef ref;
    uint32_t id = 0;
};

coop::net::Session* g_session = nullptr;
Slot g_slots[N::kMaxPeers];
std::unordered_map<uint32_t, Entry> g_byId;
std::unordered_map<void*, uint32_t> g_byActor;   // an address as an identity; the entry's ref says whether it is still the actor
uint32_t g_nextId = 1;
uint32_t g_world = 0;
bool g_endSubscribed = false;
std::vector<ue_wrap::CachedObjRef> g_births;   // the family's births since the last drain: their own bodies had not finished
size_t g_longestName = 0;                      // the longest mound name met (the wire carries kBuryNameMax)
uint32_t g_overName = 0;                       // mounds whose name is past the wire's bound: their rows are not sent
uint32_t g_noPropEid = 0;                      // grab mounds whose prop has no element id: their rows are not sent

UE_FACT_FN(kRowPullOut, "bury", L"dirthole_item_C", L"pullOut", Declared);
constexpr int kTagPullOut = 0x4252504F;  // 'BRPO'
bool g_pullWatched = false;

BirthHook g_birthHook = nullptr;   // the bury drill's (SetBirthHook)
DrainHook g_drainHook = nullptr;   // the bury drill's (SetDrainHook)
bool g_rowDropped = false;         // the red arm dropped its one row

// The dev rows of the bury drill, each a one-condition mutation at its seam, resolved once.
bool DropFirstRow() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::bury_drain_drop_row);
    return s;
}
bool PulledOff() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::bury_pulled_off);
    return s;
}

bool SlotOk(int slot) { return slot >= 1 && slot < static_cast<int>(N::kMaxPeers); }
bool OnHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }

void Drop(int slot, const char* why) {
    g_slots[slot] = Slot{};
    UE_LOGW("bury: slot %d holds no mound rows now -- %s", slot, why);
}

// The host's world changed: what was met, queued and sent belongs to the old world.
void SyncWorld() {
    const uint32_t gen = ue_wrap::world_identity::Generation();
    if (gen == g_world) return;
    g_world = gen;
    g_byId.clear();
    g_byActor.clear();
    g_births.clear();
    for (Slot& sl : g_slots) sl = Slot{};
}

// The id of `actor`, made when the lane meets it for the first time. 0 when it is not a live mound.
uint32_t Meet(void* actor) {
    if (!actor) return 0;
    const auto at = g_byActor.find(actor);
    if (at != g_byActor.end()) {
        const auto e = g_byId.find(at->second);
        if (e != g_byId.end() && e->second.ref.Raw() == actor && e->second.ref.Alive()) return at->second;
        if (e != g_byId.end()) g_byId.erase(e);   // another actor stands at that address now
        g_byActor.erase(at);
    }
    if (D::ClassIndexOf(actor) < 0) return 0;
    Entry e;
    e.ref.Set(actor);
    e.id = g_nextId++;
    g_byId[e.id] = e;
    g_byActor[actor] = e.id;
    return e.id;
}

enum class Sent : uint8_t { Sent, Skipped, Refused };

// One mound's row to `slot`, read from the actor as it stands now. Skipped when the mound ended or does not read, or its row cannot
// be made (its name is past the wire's bound, or a grab mound's prop has no element id): said, counted, and never sent.
Sent SendRow(int slot, uint32_t id) {
    const auto it = g_byId.find(id);
    if (it == g_byId.end()) return Sent::Skipped;
    void* const actor = it->second.ref.Get();
    D::Mound m;
    if (!actor || !D::Read(actor, m)) return Sent::Skipped;
    if (m.name.size() > g_longestName) g_longestName = m.name.size();
    if (m.name.size() > N::kBuryNameMax) {
        if (g_overName++ == 0 || m.name.size() == g_longestName)
            UE_LOGW("bury: a mound's name is %zu bytes, past the wire's %u: its row is not sent (%s)", m.name.size(),
                    static_cast<unsigned>(N::kBuryNameMax), m.name.c_str());
        return Sent::Skipped;
    }
    N::BuryMoundRowPayload row{};
    row.op = N::bury_op::kMoundRow;
    row.cls = static_cast<uint8_t>(m.cls);
    row.flags = static_cast<uint8_t>((m.grab ? N::kBuryFlagGrab : 0) | (m.showItem ? N::kBuryFlagShowItem : 0));
    row.id = id;
    row.place[0] = m.at.X;
    row.place[1] = m.at.Y;
    row.place[2] = m.at.Z;
    row.yaw = m.yaw;
    row.time = m.time;
    row.s = m.s;
    if (m.grab) {
        void* const ac = D::AcOf(actor);
        const coop::element::ElementId eid = ac ? coop::element::Registry::Get().EidForActor(ac) : coop::element::kInvalidId;
        if (eid == coop::element::kInvalidId || eid == 0) {
            if (g_noPropEid++ == 0)
                UE_LOGW("bury: a grab mound's prop has no element id: its row is not sent (counted)");
            return Sent::Skipped;
        }
        row.propEid = eid;
    }
    row.nameLen = static_cast<uint8_t>(m.name.size());
    std::memcpy(row.name, m.name.data(), m.name.size());
    return g_session->SendReliableToSlot(slot, N::ReliableKind::BuryState, &row, sizeof(row)) ? Sent::Sent : Sent::Refused;
}

bool SendOp(int slot, uint8_t op, uint32_t id) {
    N::BuryMoundIdPayload p{op, id};
    return g_session->SendReliableToSlot(slot, N::ReliableKind::BuryState, &p, sizeof(p));
}

// A birth, an end or a pull-out reaches the slots: at once where LIVE, queued where DRAINING. A row is sent once per slot.
void AnnounceBirth(uint32_t id) {
    for (int slot = 1; slot < static_cast<int>(N::kMaxPeers); ++slot) {
        Slot& sl = g_slots[slot];
        if (sl.state == State::Off) continue;
        if (!g_session->IsSlotWorldReady(slot)) { Drop(slot, "it is not world-ready"); continue; }
        if (sl.state == State::Draining) { sl.pending.push_back({PendKind::Birth, id}); continue; }
        if (sl.sent.count(id)) continue;
        const Sent r = SendRow(slot, id);
        if (r == Sent::Refused) Drop(slot, "a row was refused");
        else if (r == Sent::Sent) sl.sent.insert(id);
    }
}

void AnnounceOp(uint8_t op, uint32_t id) {
    const PendKind kind = op == N::bury_op::kMoundGone ? PendKind::Gone : PendKind::Pulled;
    for (int slot = 1; slot < static_cast<int>(N::kMaxPeers); ++slot) {
        Slot& sl = g_slots[slot];
        if (sl.state == State::Off) continue;
        if (!g_session->IsSlotWorldReady(slot)) { Drop(slot, "it is not world-ready"); continue; }
        if (sl.state == State::Draining) { sl.pending.push_back({kind, id}); continue; }
        if (!sl.sent.count(id)) continue;   // the slot never held this id
        if (!SendOp(slot, op, id)) { Drop(slot, "an end was refused"); continue; }
        if (op == N::bury_op::kMoundGone) sl.sent.erase(id);
    }
}

bool AnySlotOn() {
    for (int slot = 1; slot < static_cast<int>(N::kMaxPeers); ++slot)
        if (g_slots[slot].state != State::Off) return true;
    return false;
}

// The watcher's second family: the mound classes. onBirth only queues; onDrain, after the tick's prop queue, meets and tells.
bool IsMoundClass(void* cls) { return D::ClassIndexOfClass(cls) >= 0; }

void OnBirth(void* actor) {
    if (!actor || !AnySlotOn()) return;   // a slot's drain walks the list, so a birth with no slot to tell is met then
    ue_wrap::CachedObjRef ref;
    ref.Set(actor);
    g_births.push_back(ref);
}

void OnDrain(coop::net::Session*) {
    if (g_births.empty()) return;
    std::vector<ue_wrap::CachedObjRef> now;
    now.swap(g_births);
    for (const ue_wrap::CachedObjRef& ref : now) {
        void* const actor = ref.Get();
        if (!actor) continue;
        const uint32_t id = Meet(actor);
        if (id == 0) continue;
        if (g_birthHook) g_birthHook(id, actor);
        AnnounceBirth(id);
    }
}

// A mound ended: told to the slots that were sent its row, and forgotten.
void OnMoundEnd(const DS::ActorEnd& end) {
    if (!OnHost()) return;
    const auto at = g_byActor.find(end.actor);
    if (at == g_byActor.end()) return;
    const uint32_t id = at->second;
    const auto e = g_byId.find(id);
    const bool same = e != g_byId.end() && e->second.ref.Raw() == end.actor;
    g_byActor.erase(at);
    if (!same) return;
    g_byId.erase(e);
    AnnounceOp(N::bury_op::kMoundGone, id);
}

// The game's pullOut, on the host: its PRE records whether a prop was held, its POST says it. No call slot lives between them, so
// the lane keeps its own, a stack: pullOut does not nest, but a body it calls may be watched.
struct PullPre {
    void* object;
    bool held;
};
PullPre g_pullPre[8];
int g_pullDepth = 0;

sg::Verdict OnPullPre(const sg::Call& call) {
    if (!OnHost() || !call.object || g_pullDepth >= 8) return sg::Verdict::Run;
    g_pullPre[g_pullDepth++] = {call.object, D::AcOf(call.object) != nullptr};
    return sg::Verdict::Run;
}

void OnPullPost(const sg::Call& call) {
    if (!OnHost()) return;
    for (int i = g_pullDepth - 1; i >= 0; --i) {
        if (g_pullPre[i].object != call.object) continue;
        const bool held = g_pullPre[i].held;
        for (int j = i; j + 1 < g_pullDepth; ++j) g_pullPre[j] = g_pullPre[j + 1];
        --g_pullDepth;
        if (!held) return;
        const auto at = g_byActor.find(call.object);
        if (at != g_byActor.end() && !PulledOff()) AnnounceOp(N::bury_op::kMoundPulled, at->second);   // the red arm sends no pull-out
        return;
    }
}

// One slot's drain: up to kRowsPerTick rows of its snapshot, then what happened since, then the drain-done and LIVE.
void DrainSlot(int slot) {
    Slot& sl = g_slots[slot];
    if (!g_session->IsSlotWorldReady(slot)) return Drop(slot, "it is not world-ready");
    ++sl.ticks;
    size_t n = 0;
    while (n < kRowsPerTick && sl.head < sl.queue.size()) {
        const uint32_t id = sl.queue[sl.head++];
        if (sl.sent.count(id)) continue;
        if (DropFirstRow() && !g_rowDropped) {   // the red arm: the first row of the first drain is never sent
            g_rowDropped = true;
            UE_LOGI("bury: the drain of slot %d drops the row of mound id %u (bury_drain_drop_row)", slot, id);
            continue;
        }
        const Sent r = SendRow(slot, id);
        if (r == Sent::Refused) return Drop(slot, "a row was refused");
        if (r == Sent::Skipped) continue;
        sl.sent.insert(id);
        ++sl.rows;
        sl.bytes += sizeof(N::BuryMoundRowPayload);
        ++n;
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
            if (sl.sent.count(p.id)) continue;
            const Sent r = SendRow(slot, p.id);
            if (r == Sent::Refused) return Drop(slot, "a row was refused");
            if (r == Sent::Sent) {
                sl.sent.insert(p.id);
                ++sl.rows;
                sl.bytes += sizeof(N::BuryMoundRowPayload);
            }
        } else if (sl.sent.count(p.id)) {
            const uint8_t op = p.kind == PendKind::Gone ? N::bury_op::kMoundGone : N::bury_op::kMoundPulled;
            if (!SendOp(slot, op, p.id)) return Drop(slot, "an end was refused");
            if (op == N::bury_op::kMoundGone) sl.sent.erase(p.id);
        }
    }
    sl.pending.clear();
    N::BuryDrainDonePayload done{N::bury_op::kMoundDrainDone, sl.rows};
    if (!g_session->SendReliableToSlot(slot, N::ReliableKind::BuryState, &done, sizeof(done)))
        return Drop(slot, "the drain-done was refused");
    UE_LOGI("bury: drain-done slot=%d rows=%u bytes=%u ticks=%u ms=%llu longestName=%zu overName=%u noPropEid=%u", slot, sl.rows,
            sl.bytes, sl.ticks, static_cast<unsigned long long>(N::NowMs() - sl.edgeMs), g_longestName, g_overName, g_noPropEid);
    sl.state = State::Live;
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session = session;
    coop::host_spawn_watcher::RegisterFamily(&IsMoundClass, &OnBirth, &OnDrain);
    if (!g_pullWatched) g_pullWatched = sg::WatchName(kRowPullOut, kTagPullOut, &OnPullPre, &OnPullPost);
}

void Tick() {
    if (!OnHost()) return;
    SyncWorld();
    if (!g_endSubscribed && DS::Install()) g_endSubscribed = DS::SubscribeClass(L"dirthole_item_C", &OnMoundEnd);
    for (int slot = 1; slot < static_cast<int>(N::kMaxPeers); ++slot)
        if (g_slots[slot].state == State::Draining) DrainSlot(slot);
}

void OnResetEdge(int slot) {
    if (!g_session || !SlotOk(slot)) return;
    SyncWorld();
    Slot& sl = g_slots[slot];
    sl = Slot{};
    sl.state = State::Draining;
    sl.edgeMs = N::NowMs();
    std::vector<void*> held;
    if (!D::ReadHeld(held)) {
        UE_LOGW("bury: slot %d's reset edge could not read the gamemode's mound list -- its drain sends no row", slot);
    }
    for (void* actor : held)
        if (const uint32_t id = Meet(actor)) sl.queue.push_back(id);
    UE_LOGI("bury: slot %d reset edge -- %zu mound(s) queued for its drain", slot, sl.queue.size());
}

void OnPeerLeft(int slot) {
    if (SlotOk(slot)) g_slots[slot] = Slot{};
}

void SetBirthHook(BirthHook hook) { g_birthHook = hook; }

void SetDrainHook(DrainHook hook) { g_drainHook = hook; }

void* ActorOfId(uint32_t id) {
    const auto it = g_byId.find(id);
    return it == g_byId.end() ? nullptr : it->second.ref.Get();
}

}  // namespace coop::bury_host

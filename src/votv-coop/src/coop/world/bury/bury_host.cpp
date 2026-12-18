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
#include "coop/props/prop_element_tracker.h"
#include "coop/props/prop_snapshot.h"
#include "coop/world/bury/bury_hole_host.h"
#include "coop/world/bury/bury_use_host.h"
#include "coop/world/bury/bury_wire.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/dirthole_item.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <string>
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
// Waiting grab mounds asked again per slot per tick, after a mint: each costs a read of the mound.
constexpr size_t kWaitingPerTick = 8;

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
    std::vector<uint32_t> retry;   // ids whose fields did not all read: asked once more, at the next drain tick after the queue
    size_t retryHead = 0;
    bool retried = false;          // the tick after the queue ended has come: the second pass runs
    std::vector<uint32_t> waiting; // grab mounds whose prop has no element id yet: sent when the prop lane mints it
    size_t serveLeft = 0;          // the front of `waiting` still to be asked for the last mint
    std::vector<uint32_t> birthRetry;   // births whose fields did not all read: asked once more at the next tick, once the slot is live
    std::vector<Pend> pending;
    std::unordered_set<uint32_t> sent;
    uint32_t rows = 0, bytes = 0, ticks = 0;
    uint64_t edgeMs = 0;
};

struct Entry {
    ue_wrap::CachedObjRef ref;
    uint32_t id = 0;
    int32_t serial = 0;   // the actor's object-slot serial at the meeting: an end of another life at that address does not match it
};

coop::net::Session* g_session = nullptr;
Slot g_slots[N::kMaxPeers];
std::unordered_map<uint32_t, Entry> g_byId;
std::unordered_map<void*, uint32_t> g_byActor;   // an address as an identity; the entry's ref says whether it is still the actor
// A lane-local u32 per mound, never reused in a session (MTA's element ids are 17 bits, MAX_SERVER_ELEMENTS 131072 in
// reference/mtasa-blue/Shared/sdk/Common.h:33, from a FIFO stack -- CStack, reference/mtasa-blue/Shared/sdk/SharedUtil.Misc.h:914-960,
// push_front and pop_back, which CElementIDs.cpp:23-44 pops and pushes -- that hands a freed id out again only after the whole space
// has cycled): a never-reused id has no stale-id alias to guard.
uint32_t g_nextId = 1;
uint32_t g_world = 0;
bool g_endSubscribed = false;
std::vector<ue_wrap::CachedObjRef> g_births;   // the family's births since the last drain: their own bodies had not finished
size_t g_longestName = 0;                      // the longest name met, in UTF-8 bytes before any cut (the wire carries kBuryNameMax)
uint32_t g_truncated = 0;                      // rows whose name crossed cut at a character boundary, this session: it was past the wire's bound
uint32_t g_noPropEid = 0;                      // grab mounds whose prop had no element id at a row: queued until the prop lane mints it
uint32_t g_partialRows = 0;                    // rows sent with a field unread (it crosses as its default)
uint32_t g_streamedOut = 0;                     // mounds that ended by their level streaming out
bool g_streamSaid = false;
uint32_t g_unplaced = 0;                       // mounds whose class reads and place does not: no row can be made
uint32_t g_waitGaveUp = 0;                     // grab rows still waiting for their prop's element id when the prop snapshot ended
uint32_t g_forceWaitId = 0;                    // the grab row the forcing row holds (0: none yet)
std::atomic<uint32_t> g_minted{0};             // the prop lane's mints since the last tick (its callback may run on any thread)

UE_FACT_FN(kRowPullOut, "bury", L"dirthole_item_C", L"pullOut", Declared);
constexpr int kTagPullOut = 0x4252504F;  // 'BRPO'
bool g_pullWatchedTried = false;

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
bool ForceWait() {   // the forcing row: the first grab row waits for its prop until the slot's prop snapshot ends
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::bury_force_wait);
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
    e.serial = ue_wrap::reflection::SlotSerial(e.ref.Idx());
    e.id = g_nextId++;
    g_byId[e.id] = e;
    g_byActor[actor] = e.id;
    return e.id;
}

enum class Sent : uint8_t { Sent, Ended, Retry, WaitProp, Refused };

// One mound's row to `slot`, read from the actor as it stands now. A row is made for every mound the host holds: a field that did
// not read asks for a second pass (Retry) and, on the pass that is `final`, goes with the field's default; a name past the row's bound
// crosses cut at a character boundary; a grab mound whose prop has no element id yet waits for the prop lane to mint it (WaitProp). A mound
// that ended crosses nothing (Ended); one whose class reads and place does not is said and counted, since no row can name it.
Sent SendRow(int slot, uint32_t id, bool final) {
    const auto it = g_byId.find(id);
    if (it == g_byId.end()) return Sent::Ended;
    void* const actor = it->second.ref.Get();
    if (!actor) return Sent::Ended;
    D::Mound m;
    const D::ReadState state = D::ReadPartial(actor, m);
    if (state == D::ReadState::Gone) return Sent::Ended;
    if (state != D::ReadState::Whole && !final) return Sent::Retry;
    if (state == D::ReadState::Unplaced) {
        if (g_unplaced++ == 0) UE_LOGW("bury: a mound's location does not read: its row cannot be made (counted)");
        return Sent::Ended;
    }
    if (state == D::ReadState::Partial && g_partialRows++ == 0)
        UE_LOGW("bury: a mound's fields 0x%02x did not read twice: its row crosses with their defaults (counted)", m.unread);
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
        if (ForceWait() && (g_forceWaitId == 0 || g_forceWaitId == id) && !coop::prop_snapshot::IsBracketClosed(slot)) {
            if (g_forceWaitId == 0) UE_LOGI("bury: bury_force_wait holds the grab row of mound id %u until slot %d's prop snapshot ends", id, slot);
            g_forceWaitId = id;
            return Sent::WaitProp;
        }
        void* const ac = D::AcOf(actor);
        const coop::element::ElementId eid = ac ? coop::element::Registry::Get().EidForActor(ac) : coop::element::kInvalidId;
        if (eid == coop::element::kInvalidId || eid == 0) {
            if (g_noPropEid++ == 0)
                UE_LOGW("bury: a grab mound's prop has no element id yet: its row waits for the prop lane to mint it (counted)");
            return Sent::WaitProp;
        }
        row.propEid = eid;
    }
    size_t fullBytes = 0;
    const std::string name = coop::bury_wire::WireName(m.name, &fullBytes);
    if (fullBytes > g_longestName) g_longestName = fullBytes;
    if (fullBytes > N::kBuryNameMax && g_truncated++ == 0)
        UE_LOGW("bury: a mound's name is %zu bytes, past the wire's %u: it crosses cut at a character boundary (counted, said once a session)",
                fullBytes, static_cast<unsigned>(N::kBuryNameMax));
    row.nameLen = static_cast<uint8_t>(name.size());
    std::memcpy(row.name, name.data(), name.size());
    return g_session->SendReliableToSlot(slot, N::ReliableKind::BuryState, &row, sizeof(row)) ? Sent::Sent : Sent::Refused;
}

bool SendOp(int slot, uint8_t op, uint32_t id) {
    N::BuryIdPayload p{op, id};
    return g_session->SendReliableToSlot(slot, N::ReliableKind::BuryState, &p, sizeof(p));
}

// A row went to the slot: it holds the id, and its tally (the drain-done's `rows`) counts the row, whichever path sent it.
void RowSent(Slot& sl, uint32_t id) {
    sl.sent.insert(id);
    ++sl.rows;
    sl.bytes += sizeof(N::BuryMoundRowPayload);
}

// A birth, an end or a pull-out reaches the slots: at once where LIVE, queued where DRAINING. A row is sent once per slot.
void AnnounceBirth(uint32_t id) {
    for (int slot = 1; slot < static_cast<int>(N::kMaxPeers); ++slot) {
        Slot& sl = g_slots[slot];
        if (sl.state == State::Off) continue;
        if (!g_session->IsSlotWorldReady(slot)) { Drop(slot, "it is not world-ready"); continue; }
        if (sl.state == State::Draining) { sl.pending.push_back({PendKind::Birth, id}); continue; }
        if (sl.sent.count(id)) continue;
        const Sent r = SendRow(slot, id, false);
        if (r == Sent::Refused) Drop(slot, "a row was refused");
        else if (r == Sent::Sent) RowSent(sl, id);
        else if (r == Sent::WaitProp) sl.waiting.push_back(id);
        else if (r == Sent::Retry) sl.birthRetry.push_back(id);
    }
}

// A slot's births whose fields did not all read: each is asked once more, and the second read is final (an unread field goes with
// its default, counted), as a snapshot's rows are.
void ServeBirthRetries(int slot) {
    Slot& sl = g_slots[slot];
    if (sl.birthRetry.empty() || sl.state != State::Live) return;
    if (!g_session->IsSlotWorldReady(slot)) return Drop(slot, "it is not world-ready");
    std::vector<uint32_t> ids;
    ids.swap(sl.birthRetry);
    for (const uint32_t id : ids) {
        if (sl.sent.count(id)) continue;
        const Sent r = SendRow(slot, id, true);
        if (r == Sent::Refused) return Drop(slot, "a row was refused");
        if (r == Sent::Sent) RowSent(sl, id);
        else if (r == Sent::WaitProp) sl.waiting.push_back(id);
    }
}

// A slot's grab mounds that waited for their prop's element id: after a mint, the ones that waited then are each asked again, at
// most kWaitingPerTick a tick, and go when the prop has an id; one that still has none goes to the back of the list.
void ServeWaiting(int slot) {
    Slot& sl = g_slots[slot];
    if (sl.serveLeft == 0 || sl.state == State::Off) return;
    if (!g_session->IsSlotWorldReady(slot)) return Drop(slot, "it is not world-ready");
    const size_t take = std::min({kWaitingPerTick, sl.serveLeft, sl.waiting.size()});
    const std::vector<uint32_t> asked(sl.waiting.begin(), sl.waiting.begin() + static_cast<std::ptrdiff_t>(take));
    sl.waiting.erase(sl.waiting.begin(), sl.waiting.begin() + static_cast<std::ptrdiff_t>(take));
    sl.serveLeft = std::min(sl.serveLeft - take, sl.waiting.size());
    for (const uint32_t id : asked) {
        if (sl.sent.count(id)) continue;
        const Sent r = SendRow(slot, id, true);
        if (r == Sent::Refused) return Drop(slot, "a row was refused");
        if (r == Sent::Sent) {
            RowSent(sl, id);
        } else if (r == Sent::WaitProp) {
            sl.waiting.push_back(id);
        }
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

// A mound ended: told to the slots that were sent its row, and forgotten. A stream-out of its level is an end too, as grime treats a
// decal's (coop/interactables/grime_decal_host.cpp:183-190): a mound that leaves with its level holds no place for peers to keep.
// Nothing is measured of a mound streaming out, so each is counted and the first said.
void OnMoundEnd(const DS::ActorEnd& end) {
    if (!OnHost()) return;
    const auto at = g_byActor.find(end.actor);
    if (at == g_byActor.end()) return;
    const uint32_t id = at->second;
    const auto e = g_byId.find(id);
    const bool sameActor = e != g_byId.end() && e->second.ref.Raw() == end.actor;
    // An end carries the slot's serial: one of another life at this address (a destroyed mound's, with a new mound standing here
    // before the drain) is not this mound's. A serial that was never drawn (0) on either side matches.
    if (sameActor && end.actorSerial != 0 && e->second.serial != 0 && end.actorSerial != e->second.serial) return;
    g_byActor.erase(at);
    if (!sameActor) return;
    if (end.streamedOut) {
        ++g_streamedOut;
        if (!g_streamSaid) {
            g_streamSaid = true;
            UE_LOGI("bury: a host mound's level streamed out -- its mound ends (counted; none was measured before)");
        }
    }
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

bool g_pullFullSaid = false;

// An entry of the same mound still here is a call whose POST never ran (the gate runs none after a cancelled or faulted body):
// pullOut does not nest on one mound, so the next PRE drops it. A full stack is said once.
sg::Verdict OnPullPre(const sg::Call& call) {
    if (!OnHost() || !call.object) return sg::Verdict::Run;
    for (int i = 0; i < g_pullDepth; ++i) {
        if (g_pullPre[i].object != call.object) continue;
        for (int j = i; j + 1 < g_pullDepth; ++j) g_pullPre[j] = g_pullPre[j + 1];
        --g_pullDepth;
        break;
    }
    if (g_pullDepth >= 8) {
        if (!g_pullFullSaid) {
            g_pullFullSaid = true;
            UE_LOGW("bury: eight pullOut calls are open at once: a pull-out past them is not announced (said once)");
        }
        return sg::Verdict::Run;
    }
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

// What a row's send did to its slot's tally; false when the slot was dropped (a refused send).
bool Account(int slot, Slot& sl, uint32_t id, Sent r) {
    switch (r) {
    case Sent::Refused:
        Drop(slot, "a row was refused");
        return false;
    case Sent::Retry:
        sl.retry.push_back(id);
        break;
    case Sent::WaitProp:
        sl.waiting.push_back(id);
        break;
    case Sent::Sent:
        RowSent(sl, id);
        break;
    case Sent::Ended:
        break;
    }
    return true;
}

// The wait of a draining slot's drain-done ends at the event that the prop lane's snapshot for the slot is complete (its
// SnapshotComplete went out): every grab row still waiting is asked once more, and one that still has no prop element id is said and
// counted as a give-up (its client copy is swept at the drain-done; the row is still sent if the prop is minted later). False while
// the snapshot runs, or when the slot was dropped by the ask.
bool WaitEnded(int slot) {
    Slot& sl = g_slots[slot];
    if (!coop::prop_snapshot::IsBracketClosed(slot)) return false;
    sl.serveLeft = sl.waiting.size();
    while (sl.serveLeft != 0 && sl.state == State::Draining) ServeWaiting(slot);
    if (sl.state != State::Draining) return false;
    if (!sl.waiting.empty()) {
        g_waitGaveUp += static_cast<uint32_t>(sl.waiting.size());
        UE_LOGW("bury: slot %d's prop snapshot ended and %zu grab mound(s) still wait for their prop's element id: the drain-done goes "
                "without them (counted)", slot, sl.waiting.size());
    }
    return true;
}

// One slot's drain: up to kRowsPerTick ids of its snapshot (each one examined counts, sent or not), the ids whose fields did not
// all read once more at the next tick, then what happened since, then the drain-done and LIVE.
void DrainSlot(int slot) {
    Slot& sl = g_slots[slot];
    if (!g_session->IsSlotWorldReady(slot)) return Drop(slot, "it is not world-ready");
    ++sl.ticks;
    size_t n = 0;
    while (n < kRowsPerTick && sl.head < sl.queue.size()) {
        const uint32_t id = sl.queue[sl.head++];
        ++n;
        if (sl.sent.count(id)) continue;
        if (DropFirstRow() && !g_rowDropped) {   // the red arm: the first row of the first drain is never sent
            g_rowDropped = true;
            UE_LOGI("bury: the drain of slot %d drops the row of mound id %u (bury_drain_drop_row)", slot, id);
            continue;
        }
        if (!Account(slot, sl, id, SendRow(slot, id, false))) return;
    }
    if (sl.head < sl.queue.size()) return;
    if (!sl.retry.empty() && !sl.retried) {
        sl.retried = true;
        return;
    }
    while (n < kRowsPerTick && sl.retryHead < sl.retry.size()) {
        const uint32_t id = sl.retry[sl.retryHead++];
        ++n;
        if (!sl.sent.count(id) && !Account(slot, sl, id, SendRow(slot, id, true))) return;
    }
    if (sl.retryHead < sl.retry.size()) return;
    // A grab mound that waits for its prop's mint has a copy on the joiner that the drain-done would sweep: the drain-done waits.
    if (!sl.waiting.empty() && !WaitEnded(slot)) return;
    if (g_drainHook) {
        std::vector<uint32_t> owed = sl.queue;
        for (const Pend& p : sl.pending)
            if (p.kind == PendKind::Birth) owed.push_back(p.id);
        g_drainHook(slot, owed);
    }
    sl.queue.clear();
    sl.retry.clear();
    sl.head = sl.retryHead = 0;
    for (const Pend& p : sl.pending) {
        if (p.kind == PendKind::Birth) {
            if (sl.sent.count(p.id)) continue;
            const Sent r = SendRow(slot, p.id, false);
            if (r == Sent::Retry) sl.birthRetry.push_back(p.id);   // asked again once the slot is live
            else if (!Account(slot, sl, p.id, r)) return;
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
    UE_LOGI("bury: drain-done slot=%d rows=%u bytes=%u ticks=%u ms=%llu longestName=%zu truncated=%u noPropEid=%u waiting=%zu "
            "gaveUp=%u partial=%u unplaced=%u", slot, sl.rows, sl.bytes, sl.ticks, static_cast<unsigned long long>(N::NowMs() - sl.edgeMs),
            g_longestName, g_truncated, g_noPropEid, sl.waiting.size(), g_waitGaveUp, g_partialRows, g_unplaced);
    sl.state = State::Live;
    coop::bury_hole_host::OnMoundsLive(slot);   // its holes follow its mounds
}

// The prop lane's mint of a host prop's element id, any thread: it only says "a mint happened"; the tick asks the grab mounds that wait.
void OnPropMinted(void*, coop::element::ElementId) { g_minted.store(1, std::memory_order_release); }
bool g_mintSubscribed = false;

}  // namespace

void Install(coop::net::Session* session) {
    g_session = session;
    coop::host_spawn_watcher::RegisterFamily(&IsMoundClass, &OnBirth, &OnDrain);
    if (!g_pullWatchedTried) {
        g_pullWatchedTried = true;
        // A refusal is final for this game build: one attempt, the outcome said once.
        if (sg::WatchName(kRowPullOut, kTagPullOut, &OnPullPre, &OnPullPost))
            UE_LOGI("bury_host: the watch on %ls::%ls is registered", (kRowPullOut).Class(), (kRowPullOut).Name());
        else
            UE_LOGE("bury_host: the watch on %ls::%ls was refused", (kRowPullOut).Class(), (kRowPullOut).Name());
    }
    if (!g_mintSubscribed && session && session->role() == N::Role::Host) {   // only a host's prop lane mints
        g_mintSubscribed = true;   // asked once: a full table is final, and said
        if (!coop::prop_element_tracker::SubscribeHostPropExpressed(&OnPropMinted))
            UE_LOGE("bury: the prop lane's subscriber table is full -- a grab mound waiting for its prop's element id is not woken");
    }
}

void Tick() {
    if (!OnHost()) return;
    SyncWorld();
    if (!g_endSubscribed && DS::Install()) g_endSubscribed = DS::SubscribeClass(L"dirthole_item_C", &OnMoundEnd);
    for (int slot = 1; slot < static_cast<int>(N::kMaxPeers); ++slot)
        if (g_slots[slot].state == State::Draining) DrainSlot(slot);
    for (int slot = 1; slot < static_cast<int>(N::kMaxPeers); ++slot) ServeBirthRetries(slot);
    if (g_minted.exchange(0, std::memory_order_acq_rel) != 0)
        for (int slot = 1; slot < static_cast<int>(N::kMaxPeers); ++slot) g_slots[slot].serveLeft = g_slots[slot].waiting.size();
    for (int slot = 1; slot < static_cast<int>(N::kMaxPeers); ++slot) ServeWaiting(slot);
}

void OnResetEdge(int slot) {
    if (!g_session || !SlotOk(slot)) return;
    SyncWorld();
    coop::bury_hole_host::OnResetEdge(slot);   // its holes drain again after its mounds do
    Slot& sl = g_slots[slot];
    sl = Slot{};
    sl.state = State::Draining;
    sl.edgeMs = N::NowMs();
    g_forceWaitId = 0;   // the forcing row holds one grab row per drain
    std::vector<void*> held;
    if (!D::ReadHeld(held)) {
        UE_LOGW("bury: slot %d's reset edge could not read the gamemode's mound list -- its drain sends no row", slot);
    }
    for (void* actor : held)
        if (const uint32_t id = Meet(actor)) sl.queue.push_back(id);
    UE_LOGI("bury: slot %d reset edge -- %zu mound(s) queued for its drain", slot, sl.queue.size());
}

void OnDisconnect() {
    if (g_streamedOut != 0) UE_LOGI("bury: this session, %u host mound(s) ended by their level streaming out", g_streamedOut);
    g_streamedOut = 0;
    g_truncated = 0;
    g_streamSaid = false;
}

void OnPeerLeft(int slot) {
    if (!SlotOk(slot)) return;
    g_slots[slot] = Slot{};
    coop::bury_hole_host::OnPeerLeft(slot);
    coop::bury_use_host::OnPeerGone(static_cast<uint8_t>(slot));   // and a use it had asked or half sent
}

void SetBirthHook(BirthHook hook) { g_birthHook = hook; }

void SetDrainHook(DrainHook hook) { g_drainHook = hook; }

void* ActorOfId(uint32_t id) {
    const auto it = g_byId.find(id);
    return it == g_byId.end() ? nullptr : it->second.ref.Get();
}

}  // namespace coop::bury_host

// coop/interactables/drive_payload_sync.cpp -- see coop/interactables/drive_payload_sync.h.

#include "coop/interactables/drive_payload_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/bind_wait.h"
#include "coop/element/registry.h"
#include "coop/interactables/desk_snd_fx.h"    // ScopedWireApply (the shared desk wire guard)
#include "coop/interactables/drive_rack_sync.h"  // TryConsumeDenyReap: a denied rack take's ghost
#include "coop/interactables/signal_wire.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/session.h"
#include "coop/props/prop_record_claims.h"           // DeclareClassOwnedElsewhere

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/desk/drive_chain.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <map>
#include <set>
#include <mutex>
#include <string>
#include <vector>

namespace coop::drive_payload_sync {
namespace {

namespace R  = ue_wrap::reflection;
namespace DC = ue_wrap::drive_chain;
namespace SD = ue_wrap::signal_dynamic;
namespace sg = ue_wrap::script_gate;
using Clock = std::chrono::steady_clock;
using coop::element::LivePropActor;

UE_FACT_FN(kRowUpd, "drive_payload_sync", L"prop_drive_C", L"upd", Declared);
constexpr int  kTagUpd = 0x44525550;  // 'DRUP'
constexpr auto kNoteTtl = std::chrono::seconds(30);
constexpr auto kSayEvery = std::chrono::seconds(10);
constexpr auto kClassRetry = std::chrono::seconds(5);
constexpr uint16_t kDrivePayload = static_cast<uint16_t>(coop::net::ReliableKind::DrivePayload);

std::atomic<coop::net::Session*> g_session{nullptr};

// A row this peer keeps for a drive, with the drive it was kept for: the registry recycles an eid, and a row kept by
// eid alone would be put back into the next drive bound under it. The handle's serial and world tell a successor in
// the same slot, or a drive of a world since replaced, from the drive itself.
struct Kept {
    ue_wrap::CachedObjRef ref;
    uint64_t hash = 0;
    SD::Row  row;
};
std::map<uint32_t, Kept> g_lastSent;  // HOST: what every client holds, by what the host last sent or the class default
std::map<uint32_t, Kept> g_held;      // CLIENT: the host's last row, or this player's own sent row

struct Noted { ue_wrap::CachedObjRef ref; Clock::time_point until; };
std::vector<Noted> g_noted;  // CLIENT: drives this player brought into the world, until their eid binds

// HOST: the drives a client brought into the world, whose one row the host takes from that client alone. By actor
// until the drive enrols (a drop intent's copy has no eid yet), then by eid until the row comes.
struct Brought { ue_wrap::CachedObjRef ref; uint8_t slot; Clock::time_point until; };
std::vector<Brought> g_broughtPending;
struct Author { ue_wrap::CachedObjRef ref; uint8_t slot = 0xFF; };
std::map<uint32_t, Author> g_brought;  // an entry ends with its drive, so a re-issued eid inherits no author

void NoteAuthor(uint32_t eid, void* actor, uint8_t slot) {
    Author& a = g_brought[eid];
    a.ref.Set(actor);
    a.slot = slot;
}

struct Enrolled { void* actor; uint32_t eid; };
std::mutex g_enrolledMu;
std::vector<Enrolled> g_enrolled;  // MarkPropElement's enrolments, drained at Tick

// A class's default row hash, read from its default object; a failed read is retried, never cached.
struct ClassDefault { uint64_t hash = 0; bool ok = false; Clock::time_point retryAt{}; };
std::map<std::wstring, ClassDefault> g_classDefault;

bool g_applying = false;  // inside this lane's own apply or put-back
uint32_t g_nextSeq = 1;
coop::blob_chunks::Assembler g_asm;
Clock::time_point g_nextSlow{};
Clock::time_point g_nextStats{};
Clock::time_point g_nextRefusalSay[coop::net::kMaxPeers] = {};
std::set<uint32_t> g_wrongClassSaid;  // eids a row named that are no drive here (said once a session)
Counts g_counts;

// HOST: the rows taken lately from the drives clients brought, by slot and row hash. A client's own drive sends its row
// as it is born, before that client's rack sweep sends the take that drive came from, so a deny of that take arrives
// after the row was taken: ReapTakenRow finds the drive here. Ten seconds, the rack lane's deny window.
struct TakenRow {
    uint8_t slot = 0xFF;
    uint32_t eid = 0;
    ue_wrap::CachedObjRef ref;
    uint64_t hash = 0;
    Clock::time_point at{};
};
TakenRow g_takenRows[16];
size_t g_takenNext = 0;
constexpr auto kTakenTtl = std::chrono::seconds(10);

enum class Reg : uint8_t { Pending, Registered, Refused };
Reg  g_reg = Reg::Pending;
bool g_settled = false;

// The lane's own write is not a writer: a client does not put it back, the host sends it itself. Restored on every
// exit, an absorbed fault's unwind included, so a fault inside a write cannot leave every later deviation standing.
struct ApplyScope {
    bool prev;
    ApplyScope() : prev(g_applying) { g_applying = true; }
    ~ApplyScope() { g_applying = prev; }
};

bool IsHost(coop::net::Session* s) { return s && s->role() == coop::net::Role::Host; }

std::vector<uint8_t> Bytes(const SD::Row& row) { return coop::signal_wire::Serialize(row); }
uint64_t Hash(const SD::Row& row) { return coop::blob_chunks::Fnv64(Bytes(row)); }

// The row a drive of this class materialises with on a peer that ran no writer on it; false while unreadable.
bool ClassDefaultHash(void* actor, uint64_t& out) {
    const std::wstring cls = R::ClassNameOf(actor);
    ClassDefault& c = g_classDefault[cls];
    if (!c.ok) {
        const auto now = Clock::now();
        if (now < c.retryAt) return false;
        SD::Row row;
        void* cdo = R::FindClassDefaultObject(cls.c_str());
        if (!cdo || !DC::ReadDriveRow(cdo, row)) {
            c.retryAt = now + kClassRetry;
            return false;
        }
        c.hash = Hash(row);
        c.ok = true;
    }
    out = c.hash;
    return true;
}
bool IsClassDefault(void* actor, uint64_t hash) {
    uint64_t d = 0;
    return ClassDefaultHash(actor, d) && d == hash;
}

Kept* Find(std::map<uint32_t, Kept>& m, uint32_t eid, void* actor) {
    auto it = m.find(eid);
    if (it == m.end()) return nullptr;
    if (it->second.ref.Get() != actor || !it->second.ref.Alive()) {
        m.erase(it);
        return nullptr;
    }
    return &it->second;
}

void Keep(std::map<uint32_t, Kept>& m, uint32_t eid, void* actor, uint64_t hash, const SD::Row* row) {
    Kept& k = m[eid];
    k.ref.Set(actor);
    k.hash = hash;
    if (row) k.row = *row;
}

// Drops the rows kept for drives that are gone, and the authors of those drives: a drive's rows end with it.
template <typename Map>
void SweepKept(Map& m) {
    for (auto it = m.begin(); it != m.end();) it = it->second.ref.Alive() ? std::next(it) : m.erase(it);
}

std::vector<uint8_t> Blob(uint32_t eid, const std::vector<uint8_t>& bytes) {
    std::vector<uint8_t> out(4 + bytes.size());
    std::memcpy(out.data(), &eid, 4);
    std::memcpy(out.data() + 4, bytes.data(), bytes.size());
    return out;
}

// To one slot, or to every client whose world is ready but `exceptSlot`.
bool SendBytes(coop::net::Session* s, uint32_t eid, const std::vector<uint8_t>& bytes, int toSlot, int exceptSlot = -1) {
    if (!s || !s->connected()) return false;
    const std::vector<uint8_t> blob = Blob(eid, bytes);
    if (toSlot >= 0)
        return coop::blob_chunks::SendBlobToSlot(s, toSlot, coop::net::ReliableKind::DrivePayload, g_nextSeq++, blob);
    bool any = false, targets = false;
    const uint32_t seq = g_nextSeq++;
    for (int slot = 1; slot < coop::net::kMaxPeers; ++slot) {
        if (slot == exceptSlot || !s->IsSlotWorldReady(slot)) continue;
        targets = true;
        any = coop::blob_chunks::SendBlobToSlot(s, slot, coop::net::ReliableKind::DrivePayload, seq, blob) || any;
    }
    return !targets || any;  // no client to send to is a vacuous success: a joiner's seed carries the row
}

// HOST: send a drive's row to every ready client, bar `exceptSlot`, when it differs from what they hold.
void HostSendIfChanged(coop::net::Session* s, uint32_t eid, void* actor, int exceptSlot = -1) {
    SD::Row row;
    if (!DC::ReadDriveRow(actor, row)) return;
    const std::vector<uint8_t> bytes = Bytes(row);
    const uint64_t h = coop::blob_chunks::Fnv64(bytes);
    if (Kept* k = Find(g_lastSent, eid, actor); k && k->hash == h) return;
    if (!SendBytes(s, eid, bytes, -1, exceptSlot)) return;
    Keep(g_lastSent, eid, actor, h, nullptr);
    ++g_counts.sent;
}

bool TakeNote(void* actor) {
    const auto now = Clock::now();
    for (Noted& n : g_noted) {
        if (n.ref.Get() == actor && now < n.until && n.ref.Alive()) {
            n = Noted{};
            return true;
        }
    }
    return false;
}

// CLIENT: this player's own drive has its eid; its row goes to the host, and is held as sent.
void SendOwn(coop::net::Session* s, uint32_t eid, void* actor) {
    SD::Row row;
    if (!DC::ReadDriveRow(actor, row)) return;
    const std::vector<uint8_t> bytes = Bytes(row);
    const uint64_t h = coop::blob_chunks::Fnv64(bytes);
    if (IsClassDefault(actor, h)) return;  // a class-default drive has nothing the host lacks
    if (!SendBytes(s, eid, bytes, 0)) {
        UE_LOGW("drive_payload_sync: CLIENT own drive eid=%u's row was not sent (the session refused it)", eid);
        return;
    }
    Keep(g_held, eid, actor, h, &row);
    ++g_counts.ownSent;
    UE_LOGI("drive_payload_sync: CLIENT own drive eid=%u ('%ls', size %.0f) -- row to the host", eid, row.name.c_str(),
            row.size);
}

// Every game writer of the row is followed by upd() on its peer. The host sends a change; a client puts back a drive
// whose row left the one it holds, and leaves one it holds nothing for. Neither inside this lane's own apply, which
// does its own sending.
void OnUpdPost(const sg::Call& call) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || !s->connected() || g_applying) return;
    void* actor = call.object;
    const uint32_t eid = static_cast<uint32_t>(coop::element::Registry::Get().EidForActor(actor));
    if (eid == coop::element::kInvalidId) return;  // a newborn: its enrolment or its bind carries it
    if (IsHost(s)) {
        HostSendIfChanged(s, eid, actor);
        return;
    }
    Kept* k = Find(g_held, eid, actor);
    if (!k) return;
    SD::Row row;
    if (!DC::ReadDriveRow(actor, row) || Hash(row) == k->hash) return;
    const SD::Row keep = k->row;
    {
        ApplyScope scope;
        coop::desk_snd_fx::ScopedWireApply guard;
        if (DC::WriteDriveRow(actor, keep)) DC::CallDriveUpd(actor);
    }
    ++g_counts.putBack;
    UE_LOGI("drive_payload_sync: CLIENT drive eid=%u put back to the held row ('%ls', size %.0f; it read '%ls', %.0f)",
            eid, keep.name.c_str(), keep.size, row.name.c_str(), row.size);
}

// A client's row a host could write: finite and non-negative where the download reads it as an amount,
// and no name leaf the engine interns to NAME_None -- a leaf "None" in any case, which the write refuses
// and no honest sender carries, since ReadFNameLeaf reads NAME_None as empty.
bool RowSane(const SD::Row& r) {
    const float f[] = {r.size, r.decoded, r.downloadedAtQuality, r.locX, r.locY};
    for (float v : f)
        if (!std::isfinite(v)) return false;
    for (const std::wstring* leaf : {&r.object, &r.signal})
        if (::_wcsicmp(leaf->c_str(), L"None") == 0) return false;
    return r.size >= 0.f && r.decoded >= 0.f;
}

void SayRefusal(uint8_t slot, uint32_t eid, const char* why) {
    const auto now = Clock::now();
    if (slot >= coop::net::kMaxPeers || now < g_nextRefusalSay[slot]) return;
    g_nextRefusalSay[slot] = now + kSayEvery;
    UE_LOGW("drive_payload_sync: HOST refused slot %u's row for eid=%u (%s) -- answered with its own; %llu refused",
            slot, eid, why, static_cast<unsigned long long>(g_counts.refused));
}

// HOST: a client's row, taken once from the client that brought the drive while the host's copy is still at the class
// default. Any other is answered with the host's own row, to that client alone. True when taken.
bool HostTakeClientRow(coop::net::Session* s, uint32_t eid, void* actor, const SD::Row& row, uint8_t senderSlot) {
    // A denied rack take's ghost names itself by its row: the one the winning take removed.
    if (coop::drive_rack_sync::TryConsumeDenyReap(senderSlot, Hash(row))) {
        // The host's destroy, which the destroy seam sends to every peer: the drive the host spawned for that client
        // reached the others too.
        ue_wrap::engine::DestroyActor(actor);
        UE_LOGW("drive_payload_sync: reaped the denied rack-take ghost eid=%u from slot %u", eid, senderSlot);
        return false;
    }
    const char* why = nullptr;
    auto author = g_brought.find(eid);
    SD::Row mine;
    if (!DC::ReadDriveRow(actor, mine)) return false;
    if (author == g_brought.end() || author->second.slot != senderSlot || author->second.ref.Get() != actor)
        why = "not a drive that client brought";
    else if (!IsClassDefault(actor, Hash(mine))) why = "the host already holds a row for it";
    else if (!RowSane(row)) why = "a row with a non-finite or negative amount, or a None leaf";
    if (why) {
        SendBytes(s, eid, Bytes(mine), senderSlot);
        ++g_counts.refused;
        SayRefusal(senderSlot, eid, why);
        return false;
    }
    {
        ApplyScope scope;
        coop::desk_snd_fx::ScopedWireApply guard;
        if (!DC::WriteDriveRow(actor, row)) {
            // The write is all or nothing, so the drive still holds the host's row: answered like a
            // refusal, and the permission stands, since nothing landed.
            SendBytes(s, eid, Bytes(mine), senderSlot);
            ++g_counts.refused;
            SayRefusal(senderSlot, eid, "a row the drive's write refused");
            return false;
        }
        DC::CallDriveUpd(actor);
    }
    g_brought.erase(eid);   // the permission is spent by a row that landed, and only by one
    {
        TakenRow& t = g_takenRows[g_takenNext];
        g_takenNext = (g_takenNext + 1) % (sizeof(g_takenRows) / sizeof(g_takenRows[0]));
        t.slot = senderSlot;
        t.eid = eid;
        t.ref.Set(actor);
        t.hash = Hash(row);
        t.at = Clock::now();
    }
    // Every other client gets it; its author holds it already (MTA sends an accepted change to all but its source,
    // CGame.cpp:2761-2768).
    HostSendIfChanged(s, eid, actor, /*exceptSlot*/ senderSlot);
    ++g_counts.accepted;
    UE_LOGI("drive_payload_sync: HOST took slot %u's row for the drive it brought, eid=%u ('%ls', size %.0f)", senderSlot,
            eid, row.name.c_str(), row.size);
    return true;
}

void ApplyBlob(const std::vector<uint8_t>& blob, uint8_t senderSlot);

// A row held in bind_wait runs again once its drive is bound: the whole of ApplyBlob, so the role gate and the
// class test judge it again against the world as it is then.
void ReplayBlob(const uint8_t* bytes, size_t n, int senderSlot) {
    ApplyBlob(std::vector<uint8_t>(bytes, bytes + n), static_cast<uint8_t>(senderSlot));
}

void ApplyBlob(const std::vector<uint8_t>& blob, uint8_t senderSlot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || blob.size() < 5) return;
    uint32_t eid = 0;
    std::memcpy(&eid, blob.data(), 4);
    const bool host = IsHost(s);
    if (host == (senderSlot == 0)) return;  // rows go client to host and host to client, never relayed
    void* actor = LivePropActor(eid);
    if (!actor) {
        // Held for the drive's bind, the newest row winning. Not deferred: no bind is coming for this eid,
        // so there is nothing to wait for.
        if (!coop::element::bind_wait::Hold(eid, kDrivePayload, senderSlot, &ReplayBlob, blob.data(), blob.size(),
                                            /*coalesce=*/true))
            coop::element::bind_wait::NoteNeverBound(kDrivePayload, eid);
        return;
    }
    if (!DC::IsDriveClass(R::ClassOf(actor))) {
        // A live actor of another class: an identity defect to see, not a wait.
        if (g_wrongClassSaid.insert(eid).second)
            UE_LOGW("drive_payload_sync: a row for eid=%u names a live actor that is not a prop_drive_C -- dropped", eid);
        return;
    }
    SD::Row row;
    const std::vector<uint8_t> rb(blob.begin() + 4, blob.end());
    if (!coop::signal_wire::Deserialize(rb, row)) {
        if (host) SayRefusal(senderSlot, eid, "a malformed row");
        else UE_LOGW("drive_payload_sync: the host's row for eid=%u is malformed -- dropped", eid);
        return;
    }
    if (host) {
        HostTakeClientRow(s, eid, actor, row, senderSlot);
        return;
    }
    {
        ApplyScope scope;
        coop::desk_snd_fx::ScopedWireApply guard;
        if (DC::WriteDriveRow(actor, row)) DC::CallDriveUpd(actor);
    }
    SD::Row applied;
    if (DC::ReadDriveRow(actor, applied)) Keep(g_held, eid, actor, Hash(applied), &applied);
    ++g_counts.applied;
    UE_LOGI("drive_payload_sync: row applied eid=%u ('%ls', size %.0f) from the host", eid, row.name.c_str(), row.size);
}

// HOST: a drop intent's drive enrolled; its author's row is the one the host takes for it.
void ResolveBrought(void* actor, uint32_t eid) {
    for (auto it = g_broughtPending.begin(); it != g_broughtPending.end(); ++it) {
        if (it->ref.Get() != actor || !it->ref.Alive()) continue;
        NoteAuthor(eid, actor, it->slot);
        g_broughtPending.erase(it);
        return;
    }
}

void DrainEnrolled(coop::net::Session* s) {
    std::vector<Enrolled> batch;
    {
        std::lock_guard<std::mutex> lk(g_enrolledMu);
        batch.swap(g_enrolled);
    }
    for (const Enrolled& e : batch) {
        if (!e.actor || !R::IsLive(e.actor) || !DC::IsDriveClass(R::ClassOf(e.actor))) continue;
        if (static_cast<uint32_t>(coop::element::Registry::Get().EidForActor(e.actor)) != e.eid) continue;
        if (IsHost(s)) {
            ResolveBrought(e.actor, e.eid);
            // A drive born now reaches every client at its class default; a row that differs goes now, after the
            // birth's PropSpawn left in the same drain.
            uint64_t d = 0;
            if (ClassDefaultHash(e.actor, d)) Keep(g_lastSent, e.eid, e.actor, d, nullptr);
            HostSendIfChanged(s, e.eid, e.actor);
        } else if (TakeNote(e.actor)) {
            SendOwn(s, e.eid, e.actor);
        }
    }
}

// Notes that expired before their drive bound, each said once: that drive's row stays on this peer alone.
void SweepNotes() {
    const auto now = Clock::now();
    for (Noted& n : g_noted) {
        if (!n.ref.Get() || now < n.until) continue;
        UE_LOGW("drive_payload_sync: CLIENT a drive this player brought in never bound in %lld s -- its row stays here",
                static_cast<long long>(std::chrono::duration_cast<std::chrono::seconds>(kNoteTtl).count()));
        n = Noted{};
    }
    for (auto it = g_broughtPending.begin(); it != g_broughtPending.end();)
        it = (now >= it->until || !it->ref.Alive()) ? g_broughtPending.erase(it) : std::next(it);
}

}  // namespace

void Install(coop::net::Session* session) {
    // This lane owns prop_drive's data_0 by eid; the save-record lane must not write it from a second address space.
    coop::prop_record_claims::DeclareClassOwnedElsewhere(L"prop_drive_C");
    g_session.store(session, std::memory_order_release);
    if (g_reg != Reg::Pending) return;
    g_reg = sg::WatchName(kRowUpd, kTagUpd, nullptr, &OnUpdPost) ? Reg::Registered : Reg::Refused;
}

void Tick() {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!g_settled && g_reg != Reg::Pending) {
        sg::ResolvePendingNames();
        if (g_reg == Reg::Registered && sg::NameWatchLive(kRowUpd, kTagUpd)) {
            g_settled = true;
            UE_LOGI("drive_payload_sync: the watch on prop_drive_C::upd is live");
        } else if (g_reg == Reg::Refused || sg::NameWatchSettled(kRowUpd, kTagUpd)) {
            g_settled = true;
            UE_LOGE("drive_payload_sync: the watch on prop_drive_C::upd is dead -- a drive's row changes cross no peer");
        }
    }
    if (!s || !s->connected()) {
        // Outside a session nothing is held by a client; a joiner's seed carries what differs.
        std::lock_guard<std::mutex> lk(g_enrolledMu);
        g_enrolled.clear();
        return;
    }
    DrainEnrolled(s);
    const auto now = Clock::now();
    if (now >= g_nextSlow) {
        g_nextSlow = now + std::chrono::seconds(1);
        SweepNotes();
        SweepKept(g_held);
        SweepKept(g_lastSent);
        SweepKept(g_brought);
        g_asm.Sweep(now, std::chrono::seconds(20));
    }
    if (now >= g_nextStats) {
        g_nextStats = now + std::chrono::seconds(60);
        UE_LOGI("drive_payload_sync: 60s sent=%llu applied=%llu accepted=%llu putBack=%llu ownSent=%llu refused=%llu",
                (unsigned long long)g_counts.sent, (unsigned long long)g_counts.applied,
                (unsigned long long)g_counts.accepted, (unsigned long long)g_counts.putBack,
                (unsigned long long)g_counts.ownSent, (unsigned long long)g_counts.refused);
    }
}

void OnDrivePayloadChunk(const coop::net::BlobChunkPayload& p, uint8_t senderSlot) {
    std::vector<uint8_t> blob;
    if (!g_asm.OnChunk(p, senderSlot, blob)) return;
    if (!DC::EnsureResolved()) return;
    ApplyBlob(blob, senderSlot);
}

void QueueConnectBroadcastForSlot(int peerSlot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!IsHost(s) || !DC::EnsureResolved()) return;
    std::vector<coop::element::Registry::ActorIdPair> pairs;
    coop::element::Registry::Get().SnapshotActorsByType(coop::element::ElementType::Prop, pairs);
    int sent = 0, drives = 0;
    for (const auto& p : pairs) {
        if (!p.actor || !R::IsLiveByIndex(p.actor, p.internalIdx) || !DC::IsDriveClass(R::ClassOf(p.actor))) continue;
        ++drives;
        SD::Row row;
        if (!DC::ReadDriveRow(p.actor, row)) continue;
        const std::vector<uint8_t> bytes = Bytes(row);
        if (IsClassDefault(p.actor, coop::blob_chunks::Fnv64(bytes))) continue;
        if (SendBytes(s, static_cast<uint32_t>(p.id), bytes, peerSlot)) ++sent;
    }
    UE_LOGI("drive_payload_sync: seed -> joiner slot %d (%d of %d drives differ from their class default)", peerSlot,
            sent, drives);
}

void NoteOwnDrive(void* actor) {
    if (!actor) return;
    const auto now = Clock::now();
    for (Noted& n : g_noted) {
        if (!n.ref.Get()) {
            n.ref.Set(actor);
            n.until = now + kNoteTtl;
            return;
        }
    }
    Noted n;
    n.ref.Set(actor);
    n.until = now + kNoteTtl;
    g_noted.push_back(n);
}

void NoteClientBrought(void* actor, uint8_t senderSlot) {
    if (!actor || senderSlot == 0 || senderSlot >= coop::net::kMaxPeers || !DC::IsDriveClass(R::ClassOf(actor))) return;
    Brought b;
    b.ref.Set(actor);
    b.slot = senderSlot;
    b.until = Clock::now() + kNoteTtl;
    g_broughtPending.push_back(b);
}

void OnEnrolled(void* actor, uint32_t eid) {
    if (!actor || eid == 0 || !DC::IsDriveClass(R::ClassOf(actor))) return;
    std::lock_guard<std::mutex> lk(g_enrolledMu);
    g_enrolled.push_back(Enrolled{actor, eid});
}

void OnBound(uint32_t eid, void* actor, int senderSlot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !actor || !DC::IsDriveClass(R::ClassOf(actor))) return;
    if (IsHost(s)) {
        // A client's drive mirrored here: every peer starts it at the class default, and its author's row follows.
        uint64_t d = 0;
        if (ClassDefaultHash(actor, d)) Keep(g_lastSent, eid, actor, d, nullptr);
        if (senderSlot > 0 && senderSlot < coop::net::kMaxPeers)
            NoteAuthor(eid, actor, static_cast<uint8_t>(senderSlot));
        return;
    }
    if (TakeNote(actor)) SendOwn(s, eid, actor);
}

void OnPeerLeft(uint8_t slot) {
    if (slot >= coop::net::kMaxPeers) return;
    g_asm.ClearSlot(slot);
    for (auto it = g_brought.begin(); it != g_brought.end();)
        it = it->second.slot == slot ? g_brought.erase(it) : std::next(it);
    for (auto it = g_broughtPending.begin(); it != g_broughtPending.end();)
        it = it->slot == slot ? g_broughtPending.erase(it) : std::next(it);
    for (TakenRow& t : g_takenRows)
        if (t.slot == slot) t = TakenRow{};   // a recycled slot's client must not meet the last one's rows
    g_nextRefusalSay[slot] = {};
}

bool ReapTakenRow(uint8_t slot, uint64_t rowHash) {
    // drive_take_reap_off: the denied take's drive is not found among the rows taken lately, the drive deny drill's red arm.
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::drive_take_reap_off);
    if (off || !rowHash) return false;
    const auto now = Clock::now();
    // The newest match: two drives of one content from one slot within the window are the later take's, the one a deny
    // that came after the winner's removal belongs to.
    TakenRow* newest = nullptr;
    for (TakenRow& t : g_takenRows) {
        if (t.slot != slot || t.hash != rowHash || now - t.at > kTakenTtl) continue;
        if (!newest || t.at > newest->at) newest = &t;
    }
    if (!newest) return false;
    void* const actor = newest->ref.Get();
    const uint32_t eid = newest->eid;
    *newest = TakenRow{};
    if (!actor) return false;
    ue_wrap::engine::DestroyActor(actor);   // the host's destroy: the seam sends it to every peer
    UE_LOGW("drive_payload_sync: reaped the denied rack-take ghost eid=%u from slot %u (its row came before the deny)", eid,
            slot);
    return true;
}

void OnDisconnect() {
    for (TakenRow& t : g_takenRows) t = TakenRow{};
    g_lastSent.clear();
    g_held.clear();
    g_noted.clear();
    g_brought.clear();
    g_broughtPending.clear();
    {
        std::lock_guard<std::mutex> lk(g_enrolledMu);
        g_enrolled.clear();
    }
    g_asm.Clear();
    g_applying = false;
    g_counts = Counts{};
    for (auto& t : g_nextRefusalSay) t = {};
    g_wrongClassSaid.clear();
}

Counts LaneCounts() { return g_counts; }

bool DevClaimRow(void* actor) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || IsHost(s) || !actor) return false;
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(actor);
    SD::Row row;
    if (eid == coop::element::kInvalidId || !DC::ReadDriveRow(actor, row)) return false;
    return SendBytes(s, static_cast<uint32_t>(eid), Bytes(row), 0);
}

}  // namespace coop::drive_payload_sync

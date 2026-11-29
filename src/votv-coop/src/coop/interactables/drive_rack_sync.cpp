// coop/interactables/drive_rack_sync.cpp -- see coop/interactables/drive_rack_sync.h.
//
// The rack lane, split out of drive_sync. Detection is the putDriveIn and getDrive marks that
// drive_sync's bracket forwards through MarkDirtyFromVerb, plus the 1 Hz diff-gated sweep.
// Apply and prime are atomic on the game thread.

#include "coop/interactables/drive_rack_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/bind_wait.h"
#include "coop/element/registry.h"
#include "coop/interactables/desk_snd_fx.h"   // ScopedWireApply (the shared desk wire guard)
#include "coop/interactables/signal_wire.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/session.h"
#include "coop/props/prop_lifecycle.h"        // DestroyLocalProp (deny-ghost teardown)
#include "coop/props/prop_save_data.h"        // DeclareClassOwnedElsewhere (the rack's rows are this lane's)

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/desk/drive_chain.h"
#include "ue_wrap/engine/engine.h"            // SpawnActor + TryGetActorLocation (set-deny refund)
#include "ue_wrap/engine/world_identity.h"   // the world-change listener: what belongs to one world is forgotten

#include <atomic>
#include <chrono>
#include <cstring>
#include <iterator>
#include <map>
#include <set>
#include <vector>

namespace coop::drive_rack_sync {
namespace {

namespace R  = ue_wrap::reflection;
namespace DC = ue_wrap::drive_chain;
namespace SD = ue_wrap::signal_dynamic;
using Clock = std::chrono::steady_clock;
using coop::element::LivePropActor;

std::atomic<coop::net::Session*> g_session{nullptr};

constexpr uint16_t kRackState = static_cast<uint16_t>(coop::net::ReliableKind::RackState);

// ---- dirty mark (set via MarkDirtyFromVerb -- relaxed, drained at Tick) ----
std::atomic<bool> g_rackDirty{false};

// ---- baselines ----
std::map<uint32_t, uint64_t> g_rackBase;    // rack eid -> arrays blob hash
std::map<uint32_t, std::vector<uint8_t>> g_rackShadow;  // rack eid -> last canonical-form blob (client op derivation)
// MTA keeps an element's state on the element (reference/mtasa-blue/Client/mods/deathmatch/logic/CClientObject.cpp);
// ours is the engine's actor, so the lane tags each shadow with the actor it was read from.
std::map<uint32_t, ue_wrap::CachedObjRef> g_rackActor;  // rack eid -> the actor its shadow was taken from

// HOST: a box that goes holding drives, by its save key, and the drives it held. A player's pocket destroys the box and
// its take back out spawns a new one under the same key, born empty here: the drives are in no record this lane takes
// (the class is this lane's, and a client's record of it is not trusted), so the host's empty rows went out as the
// canonical and the box came back empty on every peer (VOTV-MP/Multivoid#192). The host keeps the rows it last held
// and puts them back on the first sight of an empty box of that key that a client PLACED (the host spawned it from the
// client's drop intent: a client's take out of its inventory, which parked the key at the pocket). A box that reuses the
// key and no client placed is a new box and keeps its own rows. Never a client's rows: the host's own last copy.
// Each table has its end: a gone box's rows by its key's return, the 64-key cap and the world (its box is in an
// inventory that belongs to one world), a placed key by its box's first sight, 30 s and the world. A box seen at no
// sweep before its pocket has no shadow and kept nothing, but then no peer ever read its rows either; one seen at any
// sweep is kept from its last read, and the sweep that finds the pocket notes it before it takes a placed key of the
// same sweep, so a pocket and a take-out inside one sweep keep the rows.
std::map<uint32_t, std::wstring> g_rackKey;  // rack eid -> its save key, read at its sight
struct GoneRack {
    std::vector<uint8_t> blob;   // its last canonical blob
    Clock::time_point at;
};
std::map<std::wstring, GoneRack> g_goneRacks;
constexpr size_t kMaxGoneRacks = 64;
// The keys of boxes the host spawned from a client's drop intent, until the box's first sight here (NoteClientPlaced).
std::map<std::wstring, Clock::time_point> g_clientPlaced;
constexpr size_t kMaxClientPlaced = 64;
constexpr auto kPlacedTtl = std::chrono::seconds(30);   // a placed box meets the lane at the next sweep, a second away
// CLIENT: canonicals applied since the session began, by rack eid (a drill waits on the one box's).
std::map<uint32_t, uint64_t> g_appliedByEid;

// The tables above that belong to one world and one session: forgotten at a world change, at the connect edge's prime and
// at the session's end.
void ForgetPocketed() {
    g_rackKey.clear();
    g_goneRacks.clear();
    g_clientPlaced.clear();
    g_appliedByEid.clear();
}

void OnWorldChange() noexcept { ForgetPocketed(); }

// A placed key whose box never reached a sweep (it was destroyed first, or its key did not read) goes with its time.
void PrunePlaced() {
    const auto now = Clock::now();
    for (auto it = g_clientPlaced.begin(); it != g_clientPlaced.end();)
        it = now - it->second > kPlacedTtl ? g_clientPlaced.erase(it) : std::next(it);
}

// drive_box_placed_gate_off (the drive box drill's key-reuse red): a box is given a gone box's rows at its first sight
// whether or not a client placed it, as the lane did before the placement was the event.
bool PlacedGateOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::drive_box_placed_gate_off);
    return off;
}

// True, once, for a key a client placed since the last first sight of a box of it.
bool TakeClientPlaced(const std::wstring& key) {
    const auto it = g_clientPlaced.find(key);
    if (it == g_clientPlaced.end()) return false;
    g_clientPlaced.erase(it);
    return true;
}
std::set<uint32_t> g_wrongClassSaid;  // eids a canonical named that are no rack here (said once a session)

bool g_primed = false;
bool g_wasConnected = false;

// ---- wire plumbing ----
uint32_t g_nextSeq = 1;
coop::blob_chunks::Assembler g_rackAsm;

// ---- rack take deny records, correlated by CONTENT ----
// Matching a deny on its slot alone can reap a legitimate unrelated birth from the same peer.
// Drives carry no byte discriminator, so the correlation key is the ROW CONTENT HASH: the
// loser's ghost holds exactly the row the WINNING take removed, both having raced the same
// pre-race state. The host records the removed row's hash at every successful take apply, a
// deny arms {senderSlot, rowHash}, and the reap fires when the denied ghost's payload arrives
// with a matching hash -- exact, never a false positive. The birth intent itself is authored
// normally.
struct DenyRec { uint8_t slot = 0xFF; uint64_t rowHash = 0; Clock::time_point until{}; };
DenyRec g_denies[8];
constexpr auto kDenyTtl = std::chrono::seconds(10);
// Last-removed row hash per (rackEid, idx) -- feeds the deny correlation.
struct TakenRow { uint32_t rackEid = 0; uint8_t idx = 0xFF; uint64_t rowHash = 0;
                  Clock::time_point when{}; };
TakenRow g_takenRing[8];
int g_takenNext = 0;

// ---- cadence ----
Clock::time_point g_nextSweep{};
Clock::time_point g_nextStats{};

// ---- counters (60 s line -- dead matchers visible) ----
std::atomic<uint64_t> g_cMarksRack{0};
uint64_t g_cRackOps = 0, g_cRackCanon = 0, g_cDenies = 0, g_cCanonApplied = 0;

// --------------------------------------------------------------------------
// helpers

bool IsHost() {
    auto* s = g_session.load(std::memory_order_acquire);
    return s && s->role() == coop::net::Role::Host;
}

void SnapshotRacks(std::vector<std::pair<uint32_t, void*>>& out) {
    out.clear();
    std::vector<coop::element::Registry::ActorIdPair> pairs;
    coop::element::Registry::Get().SnapshotActorsByType(coop::element::ElementType::Prop, pairs);
    for (const auto& p : pairs) {
        if (!p.actor || !R::IsLiveByIndex(p.actor, p.internalIdx)) continue;
        if (!DC::IsRackClass(R::ClassOf(p.actor))) continue;
        out.emplace_back(static_cast<uint32_t>(p.id), p.actor);
    }
}

// The rack canonical form: RackStateHead{op=3} + 16 x (u8 has + signal_wire row).
std::vector<uint8_t> RackCanonicalBlob(uint32_t rackEid, const DC::RackRow rows[DC::kRackSlots]) {
    coop::net::RackStateHead h{};
    h.rackEid = rackEid;
    h.op = 3;
    std::vector<uint8_t> out(sizeof(h));
    std::memcpy(out.data(), &h, sizeof(h));
    for (int i = 0; i < DC::kRackSlots; ++i) {
        out.push_back(rows[i].has ? 1 : 0);
        std::vector<uint8_t> rb = coop::signal_wire::Serialize(rows[i].row);
        const uint16_t len = static_cast<uint16_t>(rb.size());
        out.push_back(static_cast<uint8_t>(len & 0xFF));
        out.push_back(static_cast<uint8_t>(len >> 8));
        out.insert(out.end(), rb.begin(), rb.end());
    }
    return out;
}

bool ParseRackCanonical(const std::vector<uint8_t>& blob, DC::RackRow out[DC::kRackSlots]) {
    size_t off = sizeof(coop::net::RackStateHead);
    for (int i = 0; i < DC::kRackSlots; ++i) {
        if (off + 3 > blob.size()) return false;
        out[i].has = blob[off] != 0;
        const uint16_t len = static_cast<uint16_t>(blob[off + 1] | (blob[off + 2] << 8));
        off += 3;
        if (off + len > blob.size()) return false;
        std::vector<uint8_t> rb(blob.begin() + off, blob.begin() + off + len);
        if (!coop::signal_wire::Deserialize(rb, out[i].row)) return false;
        off += len;
    }
    return true;
}

void RecordDeny(uint8_t slot, uint64_t rowHash) {
    if (!rowHash) return;  // no correlation possible -> never arm a blind reap
    const auto now = Clock::now();
    for (auto& d : g_denies) {
        if (d.slot == 0xFF || now >= d.until) { d = {slot, rowHash, now + kDenyTtl}; return; }
    }
    g_denies[0] = {slot, rowHash, now + kDenyTtl};
}

// --------------------------------------------------------------------------
// the rack lane

bool HostBroadcastRackCanonical(uint32_t rackEid, void* rack, int toSlot /* -1 = all */) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected()) return false;
    DC::RackRow rows[DC::kRackSlots];
    int n = 0;
    if (!DC::ReadRack(rack, rows, n)) return false;
    std::vector<uint8_t> blob = RackCanonicalBlob(rackEid, rows);
    const uint32_t seq = g_nextSeq++;
    const bool sent = toSlot < 0
        ? coop::blob_chunks::SendBlob(s, coop::net::ReliableKind::RackState, seq, blob)
        : coop::blob_chunks::SendBlobToSlot(s, toSlot, coop::net::ReliableKind::RackState, seq, blob);
    // Only a send to every peer moves the shared view; a joiner's seed answers one.
    if (toSlot < 0) {
        g_rackBase[rackEid] = coop::blob_chunks::Fnv64(blob);
        g_rackShadow[rackEid] = std::move(blob);
        g_rackActor[rackEid].Set(rack);
    }
    ++g_cRackCanon;
    return sent;
}

void ClientSendRackOp(uint32_t rackEid, uint8_t op, uint8_t idx, const SD::Row* row) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected()) return;
    coop::net::RackStateHead h{};
    h.rackEid = rackEid;
    h.op = op;
    h.idx = idx;
    std::vector<uint8_t> blob(sizeof(h));
    std::memcpy(blob.data(), &h, sizeof(h));
    if (row) {
        std::vector<uint8_t> rb = coop::signal_wire::Serialize(*row);
        blob.insert(blob.end(), rb.begin(), rb.end());
    }
    coop::blob_chunks::SendBlobToSlot(s, 0, coop::net::ReliableKind::RackState, g_nextSeq++, blob);
    ++g_cRackOps;
}

// Derive index ops from the shadow (client) or broadcast canonical (host).
// HOST: the boxes seen before that are gone now, those holding a drive kept by key (the oldest goes past the cap).
void NoteGoneRacks(const std::vector<std::pair<uint32_t, void*>>& live) {
    std::set<uint32_t> here;
    for (const auto& r : live) here.insert(r.first);
    for (auto it = g_rackActor.begin(); it != g_rackActor.end();) {
        if (here.count(it->first) || it->second.Get()) { ++it; continue; }
        const uint32_t eid = it->first;
        const auto key = g_rackKey.find(eid);
        const auto sh = g_rackShadow.find(eid);
        DC::RackRow rows[DC::kRackSlots];
        int held = 0;
        if (sh != g_rackShadow.end() && ParseRackCanonical(sh->second, rows))
            for (const DC::RackRow& r : rows) held += r.has ? 1 : 0;
        if (held && key != g_rackKey.end() && !key->second.empty()) {
            if (g_goneRacks.size() >= kMaxGoneRacks && !g_goneRacks.count(key->second)) {
                auto oldest = g_goneRacks.begin();
                for (auto g = g_goneRacks.begin(); g != g_goneRacks.end(); ++g)
                    if (g->second.at < oldest->second.at) oldest = g;
                g_goneRacks.erase(oldest);
            }
            g_goneRacks[key->second] = GoneRack{sh->second, Clock::now()};
            UE_LOGI("drive_rack: host rack eid=%u key '%ls' went holding %d drive(s) -- its rows are kept for its return",
                    eid, key->second.c_str(), held);
        }
        g_rackBase.erase(eid);
        g_rackShadow.erase(eid);
        if (key != g_rackKey.end()) g_rackKey.erase(key);
        it = g_rackActor.erase(it);
    }
}

// HOST: a box first seen here empty whose key went holding drives gets those rows back, through the rack's own rows and
// gen(), before its canonical goes out. True when it put them back.
bool RestoreReturnedRack(uint32_t eid, void* rack, const std::wstring& key, DC::RackRow rows[DC::kRackSlots]) {
    // drive_box_restore_off: the box comes back as the host spawned it, the drive box drill's red arm.
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::drive_box_restore_off);
    const auto g = g_goneRacks.find(key);
    if (off || key.empty() || g == g_goneRacks.end()) return false;
    for (int i = 0; i < DC::kRackSlots; ++i)
        if (rows[i].has) return false;   // it came back holding drives of its own: those stand
    DC::RackRow kept[DC::kRackSlots];
    if (!ParseRackCanonical(g->second.blob, kept)) return false;
    int n = 0;
    {
        coop::desk_snd_fx::ScopedWireApply guard;
        for (int i = 0; i < DC::kRackSlots; ++i) {
            DC::WriteRackRow(rack, i, kept[i]);
            n += kept[i].has ? 1 : 0;
        }
        DC::CallRackGen(rack);
    }
    g_goneRacks.erase(g);
    int read = 0;
    DC::ReadRack(rack, rows, read);
    UE_LOGI("drive_rack: host rack eid=%u key '%ls' came back empty -- the %d drive(s) it went with are put back", eid,
            key.c_str(), n);
    return true;
}

void SweepRacks(bool announce) {
    std::vector<std::pair<uint32_t, void*>> racks;
    SnapshotRacks(racks);
    const bool host = IsHost();
    if (host) {
        PrunePlaced();
        NoteGoneRacks(racks);   // before the first sights below: a pocket and a take-out in this sweep keep the rows
    }
    for (const auto& [eid, rack] : racks) {
        DC::RackRow rows[DC::kRackSlots];
        int n = 0;
        if (!DC::ReadRack(rack, rows, n)) continue;
        std::vector<uint8_t> blob = RackCanonicalBlob(eid, rows);
        const uint64_t h = coop::blob_chunks::Fnv64(blob);
        auto it = g_rackBase.find(eid);
        const auto act = g_rackActor.find(eid);
        const bool sameActor = act != g_rackActor.end() && act->second.Is(rack);
        if (it != g_rackBase.end() && sameActor && it->second == h) continue;
        if (!announce || it == g_rackBase.end() || !sameActor) {  // first sight of this actor
            if (host) {
                const std::wstring key = ue_wrap::prop::GetInteractableKeyString(rack);
                g_rackKey[eid] = key;
                // The place is consumed at the box's first sight whether or not a gone box waits for its key.
                const bool placed = announce && (TakeClientPlaced(key) || PlacedGateOff());
                if (placed && RestoreReturnedRack(eid, rack, key, rows)) {
                    blob = RackCanonicalBlob(eid, rows);
                    g_rackBase[eid] = coop::blob_chunks::Fnv64(blob);
                    g_rackShadow[eid] = std::move(blob);
                    g_rackActor[eid].Set(rack);
                    HostBroadcastRackCanonical(eid, rack, -1);
                    continue;
                }
            }
            g_rackBase[eid] = h;
            g_rackShadow[eid] = std::move(blob);
            if (announce && host) {
                // A rack born holding rows reaches the clients here, not through a record. MTA pushes an element's
                // state at its creation (reference/mtasa-blue/Server/mods/deathmatch/logic/
                // CStaticFunctionDefinitions.cpp); a rack's birth is the game's own, so the sweep finds it.
                const bool sent = HostBroadcastRackCanonical(eid, rack, -1);
                UE_LOGI("drive_rack: host rack eid=%u first seen mid-session -- canonical %s", eid,
                        sent ? "sent" : "not sent (no peer accepted it; a joiner gets it in its connect seed)");
            }
            g_rackActor[eid].Set(rack);
            continue;
        }
        if (host) {
            // Record organically-removed rows into the taken ring too (the
            // host's own player winning a take race must arm the same
            // content correlation as a client-op take).
            DC::RackRow prev[DC::kRackSlots];
            auto sh = g_rackShadow.find(eid);
            if (sh != g_rackShadow.end() && ParseRackCanonical(sh->second, prev)) {
                for (int i = 0; i < DC::kRackSlots; ++i) {
                    if (prev[i].has && !rows[i].has) {
                        g_takenRing[g_takenNext] = {eid, static_cast<uint8_t>(i),
                            coop::blob_chunks::Fnv64(coop::signal_wire::Serialize(prev[i].row)),
                            Clock::now()};
                        g_takenNext = (g_takenNext + 1) % 8;
                    }
                }
            }
            g_rackBase[eid] = h;
            g_rackShadow[eid] = blob;
            g_rackActor[eid].Set(rack);
            HostBroadcastRackCanonical(eid, rack, -1);
            UE_LOGI("drive_rack: host rack eid=%u organic change -- canonical broadcast", eid);
        } else {
            // Client: derive ops vs the shadow, send to host, keep the shadow
            // at the SENT state (the canonical will confirm / correct).
            DC::RackRow prev[DC::kRackSlots];
            bool havePrev = false;
            auto sh = g_rackShadow.find(eid);
            if (sh != g_rackShadow.end()) havePrev = ParseRackCanonical(sh->second, prev);
            for (int i = 0; i < DC::kRackSlots; ++i) {
                const bool was = havePrev && prev[i].has;
                if (was && !rows[i].has) {
                    // Remember the removed row's hash (the deny content match).
                    g_takenRing[g_takenNext] = {eid, static_cast<uint8_t>(i),
                        coop::blob_chunks::Fnv64(coop::signal_wire::Serialize(prev[i].row)),
                        Clock::now()};
                    g_takenNext = (g_takenNext + 1) % 8;
                    ClientSendRackOp(eid, 1, static_cast<uint8_t>(i), nullptr);
                    UE_LOGI("drive_rack: rack eid=%u take idx=%d -> host", eid, i);
                } else if (rows[i].has && (!was ||
                           coop::blob_chunks::Fnv64(coop::signal_wire::Serialize(prev[i].row)) !=
                           coop::blob_chunks::Fnv64(coop::signal_wire::Serialize(rows[i].row)))) {
                    ClientSendRackOp(eid, 0, static_cast<uint8_t>(i), &rows[i].row);
                    UE_LOGI("drive_rack: rack eid=%u set idx=%d -> host", eid, i);
                }
            }
            g_rackBase[eid] = h;
            g_rackShadow[eid] = std::move(blob);
            g_rackActor[eid].Set(rack);
        }
    }
}

void HostApplyRackOp(const coop::net::RackStateHead& h, const std::vector<uint8_t>& blob,
                     uint8_t senderSlot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s) return;
    void* rack = LivePropActor(h.rackEid);
    if (!rack || !DC::IsRackClass(R::ClassOf(rack))) return;
    DC::RackRow rows[DC::kRackSlots];
    int n = 0;
    if (!DC::ReadRack(rack, rows, n) || h.idx >= DC::kRackSlots) return;

    auto deny = [&](uint8_t origOp) {
        coop::net::RackStateHead d{};
        d.rackEid = h.rackEid;
        d.op = 2;
        d.idx = h.idx;
        d._pad0 = origOp;
        std::vector<uint8_t> db(sizeof(d));
        std::memcpy(db.data(), &d, sizeof(d));
        if (senderSlot != 0 && senderSlot < coop::net::kMaxPeers)
            coop::blob_chunks::SendBlobToSlot(s, senderSlot,
                coop::net::ReliableKind::RackState, g_nextSeq++, db);
        ++g_cDenies;
    };

    if (h.op == 0) {  // set{idx, row}
        SD::Row row;
        std::vector<uint8_t> rb(blob.begin() + sizeof(h), blob.end());
        if (!coop::signal_wire::Deserialize(rb, row)) return;
        if (rows[h.idx].has) {
            // Raced: the slot filled first. Deny + REFUND: the presser's drive
            // actor is already destroyed on its side; the host rematerializes
            // it at the rack (host-authored spawn -> the watcher fans it; the
            // row goes at the drive's enrolment, drive_payload_sync).
            deny(0);
            // The refund spawns above the rack; a rack that cannot be read places nothing.
            ue_wrap::FVector loc{};
            const bool rackRead = ue_wrap::engine::TryGetActorLocation(rack, loc);
            void* refunded = rackRead ? ue_wrap::engine::SpawnActor(DC::DriveClass(), {loc.X, loc.Y, loc.Z + 120.f})
                                      : nullptr;
            if (refunded) {
                coop::desk_snd_fx::ScopedWireApply guard;
                DC::WriteDriveRow(refunded, row);
                DC::CallDriveUpd(refunded);
            }
            UE_LOGW("drive_rack: rack eid=%u set idx=%u from slot %u RACED -- denied + refund %s",
                    h.rackEid, h.idx, senderSlot,
                    refunded ? "spawned" : (rackRead ? "SPAWN FAILED" : "LOST (the rack's location unread)"));
            return;
        }
        DC::RackRow in;
        in.has = true;
        in.row = row;
        {
            coop::desk_snd_fx::ScopedWireApply guard;
            if (!DC::WriteRackRow(rack, h.idx, in)) return;
            DC::CallRackGen(rack);
        }
        HostBroadcastRackCanonical(h.rackEid, rack, -1);
        UE_LOGI("drive_rack: host applied rack set eid=%u idx=%u from slot %u",
                h.rackEid, h.idx, senderSlot);
    } else if (h.op == 1) {  // take{idx}
        if (!rows[h.idx].has) {
            deny(1);
            // Arm the CONTENT-correlated reap: the loser's ghost carries the
            // row the winning take removed at this (rackEid, idx).
            uint64_t rowHash = 0;
            const auto now = Clock::now();
            for (const auto& t : g_takenRing) {
                if (t.rackEid == h.rackEid && t.idx == h.idx &&
                    now - t.when < kDenyTtl) { rowHash = t.rowHash; break; }
            }
            RecordDeny(senderSlot, rowHash);
            UE_LOGW("drive_rack: rack eid=%u take idx=%u from slot %u RACED -- denied%s",
                    h.rackEid, h.idx, senderSlot,
                    rowHash ? " + content-reap armed" : " (no row hash -- no reap)");
            return;
        }
        // Record the removed row's hash BEFORE clearing (the deny correlation).
        g_takenRing[g_takenNext] = {h.rackEid, h.idx,
            coop::blob_chunks::Fnv64(coop::signal_wire::Serialize(rows[h.idx].row)),
            Clock::now()};
        g_takenNext = (g_takenNext + 1) % 8;
        DC::RackRow in;  // has=false, empty row
        {
            coop::desk_snd_fx::ScopedWireApply guard;
            if (!DC::WriteRackRow(rack, h.idx, in)) return;
            DC::CallRackGen(rack);
        }
        HostBroadcastRackCanonical(h.rackEid, rack, -1);
        UE_LOGI("drive_rack: host applied rack take eid=%u idx=%u from slot %u",
                h.rackEid, h.idx, senderSlot);
    }
}

// A canonical held in bind_wait runs again once its rack is bound: the whole of ClientApplyRackBlob.
void ReplayRack(const uint8_t* bytes, size_t n, int senderSlot);

void ClientApplyRackBlob(const coop::net::RackStateHead& h, const std::vector<uint8_t>& blob, uint8_t senderSlot) {
    if (h.op == 2) {  // deny: destroy OUR ghost from that exact take (content-matched)
        // Never sweep all untracked drives -- a legitimate fresh birth would die too. The denied
        // take's ghost carries the row that sat at (rackEid, idx) in OUR shadow, so match by
        // content hash.
        uint64_t wantHash = 0;
        {
            const auto now = Clock::now();
            for (const auto& t : g_takenRing) {
                if (t.rackEid == h.rackEid && t.idx == h.idx &&
                    now - t.when < kDenyTtl) { wantHash = t.rowHash; break; }
            }
        }
        int destroyed = 0;
        // Every drive class: a row taken out comes back as its own class (explosive, ae, unbreakable, the debug ones
        // are prop_drive_C subclasses).
        std::vector<void*> drives;
        if (wantHash)
            if (void* const base = ue_wrap::object_index::ClassByName(L"prop_drive_C"))
                ue_wrap::object_index::ForEachInstanceOfKind(base, [](void* ctx, void* o, int32_t) {
                    static_cast<std::vector<void*>*>(ctx)->push_back(o);
                }, &drives);
        if (wantHash) {
            for (void* obj : drives) {
                if (!obj || !R::IsLive(obj)) continue;
                if (coop::element::Registry::Get().EidForActor(obj) !=
                    coop::element::kInvalidId) continue;
                SD::Row grow;
                if (!DC::ReadDriveRow(obj, grow)) continue;
                if (coop::blob_chunks::Fnv64(coop::signal_wire::Serialize(grow)) != wantHash)
                    continue;
                coop::prop_lifecycle::DestroyLocalProp(obj, /*deferred*/true);
                ++destroyed;
                break;
            }
        }
        UE_LOGW("drive_rack: rack op=%u idx=%u DENIED by host -- %d content-matched ghost(s) "
                "destroyed%s", h._pad0, h.idx, destroyed,
                wantHash ? "" : " (no shadow row -- nothing destroyed; host reaps by payload)");
        return;
    }
    if (h.op != 3) return;  // clients only ever apply canonical (+deny)
    void* rack = LivePropActor(h.rackEid);
    if (!rack) {
        // Held for the rack's bind, the newest canonical winning (a canonical is an absolute state). MTA drops
        // an RPC whose element is not there yet (reference/mtasa-blue/Client/mods/deathmatch/logic/rpc/
        // CRPCFunctions.cpp), which its one ordered stream makes safe; a canonical here can still reach a rack
        // whose spawn has not bound. Not deferred: no bind is coming for this eid, so nothing waits.
        if (!coop::element::bind_wait::Hold(h.rackEid, kRackState, senderSlot, &ReplayRack, blob.data(), blob.size(),
                                            /*coalesce=*/true))
            coop::element::bind_wait::NoteNeverBound(kRackState, h.rackEid);
        return;
    }
    if (!DC::IsRackClass(R::ClassOf(rack))) {
        // A live actor of another class: an identity defect to see, not a wait.
        if (g_wrongClassSaid.insert(h.rackEid).second)
            UE_LOGW("drive_rack: a canonical for eid=%u names a live actor that is not a prop_driveRack_C -- dropped",
                    h.rackEid);
        return;
    }
    // Drain before adopt: push any local pending diff as ops FIRST.
    SweepRacks(/*announce*/true);
    DC::RackRow rows[DC::kRackSlots];
    if (!ParseRackCanonical(blob, rows)) {
        UE_LOGW("drive_rack: rack canonical eid=%u malformed -- dropped", h.rackEid);
        return;
    }
    {
        coop::desk_snd_fx::ScopedWireApply guard;
        for (int i = 0; i < DC::kRackSlots; ++i) DC::WriteRackRow(rack, i, rows[i]);
        DC::CallRackGen(rack);
    }
    DC::RackRow now[DC::kRackSlots];
    int n = 0;
    if (DC::ReadRack(rack, now, n)) {
        std::vector<uint8_t> nb = RackCanonicalBlob(h.rackEid, now);
        g_rackBase[h.rackEid] = coop::blob_chunks::Fnv64(nb);
        g_rackShadow[h.rackEid] = std::move(nb);
        g_rackActor[h.rackEid].Set(rack);
    }
    ++g_cCanonApplied;
    ++g_appliedByEid[h.rackEid];
    UE_LOGI("drive_rack: rack canonical adopted eid=%u", h.rackEid);
}

void ReplayRack(const uint8_t* bytes, size_t n, int senderSlot) {
    coop::net::RackStateHead h{};
    if (n < sizeof h) return;
    std::memcpy(&h, bytes, sizeof h);
    ClientApplyRackBlob(h, std::vector<uint8_t>(bytes, bytes + n), static_cast<uint8_t>(senderSlot));
}

void PrimeRacks() {
    ForgetPocketed();
    g_rackBase.clear();
    g_rackShadow.clear();
    g_rackActor.clear();
    SweepRacks(/*announce*/false);
}

}  // namespace

// --------------------------------------------------------------------------

void Install(coop::net::Session* session) {
    // This lane owns prop_driveRack's rows by canonical; the save-record lane's loadData must not
    // rewrite them from a second address space (a reset there reads as the player taking every
    // drive). Idempotent -- only a NEW claim does any work -- so a per-tick call is safe.
    coop::prop_save_data::DeclareClassOwnedElsewhere(L"prop_driveRack_C");
    g_session.store(session, std::memory_order_release);
    static bool s_listening = false;
    if (!s_listening) {
        s_listening = true;
        if (!ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange))
            UE_LOGE("drive_rack: the world-change list is full -- the pocketed boxes' tables are forgotten at the session's end only");
    }
    // Verb matchers live in drive_sync (one-callback-per-verb-name; putDriveIn
    // is shared slot/rack ctx) -- it forwards rack marks via MarkDirtyFromVerb.
}

void Tick() {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s) return;
    if (!DC::EnsureResolved()) return;

    // Connect seed: (re-)prime silently at the connected rising edge so the
    // state AT connect is the ground truth (no pre-connect edge storms).
    const bool conn = s->connected();
    if (!g_primed || (conn && !g_wasConnected)) {
        PrimeRacks();
        g_primed = true;
        UE_LOGI("drive_rack: baselines primed (%s)", conn ? "connect seed" : "boot");
    }
    g_wasConnected = conn;
    if (!conn) return;

    // Barrier drain: verb dirty-mark -> immediate diff-gated processing.
    if (g_rackDirty.exchange(false, std::memory_order_relaxed))
        SweepRacks(/*announce*/true);

    const auto now = Clock::now();
    if (now >= g_nextSweep) {  // 1 Hz safety sweep (matcher gaps)
        g_nextSweep = now + std::chrono::seconds(1);
        SweepRacks(/*announce*/true);
        g_rackAsm.Sweep(now, std::chrono::seconds(20));
    }

    if (now >= g_nextStats) {
        g_nextStats = now + std::chrono::seconds(60);
        UE_LOGI("drive_rack: 60s marks=%llu | ops=%llu canon=%llu applied=%llu | denies=%llu",
                (unsigned long long)g_cMarksRack.load(std::memory_order_relaxed),
                (unsigned long long)g_cRackOps, (unsigned long long)g_cRackCanon,
                (unsigned long long)g_cCanonApplied, (unsigned long long)g_cDenies);
    }
}

void OnRackStateChunk(const coop::net::BlobChunkPayload& p, uint8_t senderSlot) {
    std::vector<uint8_t> blob;
    if (!g_rackAsm.OnChunk(p, senderSlot, blob)) return;
    if (!DC::EnsureResolved()) return;
    coop::net::RackStateHead h{};
    if (blob.size() < sizeof(h)) return;
    std::memcpy(&h, blob.data(), sizeof(h));
    if (IsHost()) {
        if (h.op == 0 || h.op == 1) HostApplyRackOp(h, blob, senderSlot);
        // ops 2/3 never legitimately arrive at the host
    } else {
        ClientApplyRackBlob(h, blob, senderSlot);
    }
}

void QueueConnectBroadcastForSlot(int peerSlot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != coop::net::Role::Host) return;
    if (!DC::EnsureResolved()) return;
    std::vector<std::pair<uint32_t, void*>> racks;
    SnapshotRacks(racks);
    for (const auto& [eid, rack] : racks)
        HostBroadcastRackCanonical(eid, rack, peerSlot);
    UE_LOGI("drive_rack: connect seed -> joiner slot %d (%zu racks)", peerSlot, racks.size());
}

void MarkDirtyFromVerb() {
    g_rackDirty.store(true, std::memory_order_relaxed);
    g_cMarksRack.fetch_add(1, std::memory_order_relaxed);
}

bool TryConsumeDenyReap(uint8_t senderSlot, uint64_t rowHash) {
    const auto now = Clock::now();
    for (auto& d : g_denies) {
        if (d.slot == senderSlot && d.rowHash == rowHash && now < d.until) {
            d = DenyRec{};
            return true;
        }
    }
    return false;
}

bool HostSeesRack(uint32_t rackEid) {
    return g_rackBase.count(rackEid) != 0;
}

uint64_t HostCanonicalsSent() {
    return g_cRackCanon;
}

uint64_t CanonicalsAppliedFor(uint32_t rackEid) {
    const auto it = g_appliedByEid.find(rackEid);
    return it == g_appliedByEid.end() ? 0 : it->second;
}

bool HostKeepsRowsOf(const std::wstring& key) {
    return g_goneRacks.count(key) != 0;
}

void NoteClientPlaced(void* actor, const std::wstring& key) {
    if (!IsHost() || !actor || key.empty() || !DC::EnsureResolved() || !DC::IsRackClass(R::ClassOf(actor))) return;
    if (g_clientPlaced.size() >= kMaxClientPlaced && !g_clientPlaced.count(key)) {
        auto oldest = g_clientPlaced.begin();
        for (auto p = g_clientPlaced.begin(); p != g_clientPlaced.end(); ++p)
            if (p->second < oldest->second) oldest = p;
        g_clientPlaced.erase(oldest);
    }
    g_clientPlaced[key] = Clock::now();
}

void OnDisconnect() {
    ForgetPocketed();
    g_wrongClassSaid.clear();
    g_rackDirty.store(false, std::memory_order_relaxed);
    g_rackBase.clear();
    g_rackShadow.clear();
    g_rackActor.clear();
    g_rackAsm.Clear();
    for (auto& d : g_denies) d = DenyRec{};
    for (auto& t : g_takenRing) t = TakenRow{};
    g_takenNext = 0;
    g_primed = false;
    g_wasConnected = false;
    g_session.store(nullptr, std::memory_order_release);
    UE_LOGI("drive_rack: teardown (baselines/shadow/deny+taken rings cleared)");
}

}  // namespace coop::drive_rack_sync

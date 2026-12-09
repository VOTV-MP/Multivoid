// coop/interactables/claim_table.cpp -- the device claim table: the host's arbitration and the client's mirror of it.
// The host also holds a row to its class: the end request, the bound, the cooldown marker, the budget of claims.
// See coop/interactables/device_occupancy.h and coop/interactables/claim_classes.h.

#include "coop/interactables/device_occupancy.h"

#include "device_occupancy_internal.h"  // co-located private header (src tree, not include/)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/claim_classes.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"

#include "ue_wrap/core/log.h"

#include <chrono>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::device_occupancy {
namespace {

using coop::net::WireKeyFromString;
using coop::net::StringFromWireKey;
namespace CC = coop::claim_classes;
using Clock = std::chrono::steady_clock;

// The rows of one peer: at most this many keys at once, whatever their classes.
constexpr size_t kMaxRowsPerSlot = 16;
// A client's claims (never its releases): a burst of 8, then 8 a second. The refusals the host answers are held to
// 4 a second, so a client past its budget costs the host one log line a window and a few small replies.
constexpr coop::net::IntentBudget kClaimBudget{8.0f, 8.0f};
constexpr coop::net::IntentBudget kReplyBudget{4.0f, 4.0f};

// One key's row: the holding peer slot, and the generation of the grant that wrote it. On the host this is the
// authoritative arbitration table; on a client it is the host-broadcast mirror the deny gate reads. All access is
// game-thread serial (the pump tick, the feed drain, the observers); one mutex is the table's guard for its rows,
// markers and generations alike. The rest is the host's: the peer's session generation and the grant's age (the
// timers are keyed to them), the class the row was granted under, and the end request in flight.
struct Row {
    uint8_t slot = 0xFF;
    uint8_t gen = 0;
    uint32_t peerGen = 0;
    Clock::time_point grantedAt{};
    bool hasClass = false;
    bool fsmHold = false;
    CC::Rule cls;
    bool endPending = false;
    Clock::time_point endPendingSince{};
};
std::mutex g_mutex;
std::unordered_map<std::wstring, Row> g_rows;

// HOST: the host ended the row of `key` held by `slot` (session generation `peerGen`); until `until` the peer is
// refused the key. `said`: the reconciler told the log of it once. Guarded by g_mutex like the rows: a grant reads
// it inside the row lock.
struct Marker {
    std::wstring key;
    uint8_t slot = 0xFF;
    uint32_t peerGen = 0;
    Clock::time_point until{};
    bool said = false;
};
std::vector<Marker> g_markers;

// HOST: the last generation each key was granted at, and when its row last ended, kept past the row so a key's
// generations rise across grants. A client picks the keys of a prefix class, so the map is bounded: past
// kMaxGenEntries the oldest entry that can no longer matter is dropped -- no row (so no pending end), no marker, and
// its row ended more than kGenKeep ago, when every ordered message about it is long delivered. While no entry is that
// old the map passes the cap by what the claim budget admits in kGenKeep.
struct GenEntry {
    uint8_t gen = 0;
    Clock::time_point endedAt{};   // the epoch while a row stands
};
constexpr size_t kMaxGenEntries = 4096;
constexpr std::chrono::seconds kGenKeep{60};
std::unordered_map<std::wstring, GenEntry> g_lastGen;

// A developer's observer of the table's changes (device_occupancy.h, dev::SetObserver).
dev::ObserverFn g_observer = nullptr;

// CLIENT: a developer's gate on the mirror (device_occupancy.h, dev::SetMirrorGate) and the rows it holds, oldest first.
struct HeldRow {
    coop::net::DeviceClaimPayload p;
    std::wstring key;
    uint8_t senderSlot = 0;
    uint64_t arrivedMs = 0;
};
dev::MirrorGateFn g_mirrorGate = nullptr;
std::vector<HeldRow> g_heldRows;

// HOST: each peer's budget of claims and of answers to them, valid for the session generation of the slot's occupant
// (the slot's next occupant starts full).
coop::net::IntentBucket g_claimBucket[coop::net::kMaxPeers];
coop::net::IntentBucket g_replyBucket[coop::net::kMaxPeers];
uint32_t g_bucketPeerGen[coop::net::kMaxPeers] = {};

// HOST: what a client sent that no client may send (an op only the host sends, or none at all), the claims the host
// refused, and the refusals it did not answer for the reply cap. Each is counted and said once per window.
coop::net::RefusalTally g_malformed{"device_claim"};
coop::net::RefusalTally g_refused{"device_claim"};
coop::net::RefusalTally g_replyDropped{"device_claim"};

// A marker of `key` that still refuses, whoever it is of. Call under g_mutex.
bool HasMarker(const std::wstring& key, Clock::time_point now) {
    for (const Marker& m : g_markers)
        if (m.key == key && m.until > now) return true;
    return false;
}

// Drop the oldest entry of g_lastGen that can no longer matter, if there is one. Call under g_mutex.
void EvictOneGen(Clock::time_point now) {
    auto oldest = g_lastGen.end();
    for (auto it = g_lastGen.begin(); it != g_lastGen.end(); ++it) {
        const Clock::time_point ended = it->second.endedAt;
        if (ended == Clock::time_point{} || now - ended <= kGenKeep) continue;
        if (oldest != g_lastGen.end() && ended >= oldest->second.endedAt) continue;
        if (g_rows.count(it->first) != 0 || HasMarker(it->first, now)) continue;
        oldest = it;
    }
    if (oldest != g_lastGen.end()) g_lastGen.erase(oldest);
}

// A grant's generation: rising per key, wrapping 255 to 1 (0 is "none"). Call under g_mutex.
uint8_t NextGen(const std::wstring& key, Clock::time_point now) {
    auto it = g_lastGen.find(key);
    if (it == g_lastGen.end()) {
        if (g_lastGen.size() >= kMaxGenEntries) EvictOneGen(now);
        it = g_lastGen.emplace(key, GenEntry{}).first;
    }
    GenEntry& e = it->second;
    e.gen = e.gen == 255 ? uint8_t{1} : static_cast<uint8_t>(e.gen + 1);
    e.endedAt = Clock::time_point{};
    return e.gen;
}

// The marker of (key, slot, peerGen) that still refuses, or null. Expired markers go. Call under g_mutex.
Marker* ActiveMarker(const std::wstring& key, uint8_t slot, uint32_t peerGen, Clock::time_point now) {
    for (size_t i = 0; i < g_markers.size();) {
        if (g_markers[i].until <= now) {
            g_markers.erase(g_markers.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        if (g_markers[i].key == key && g_markers[i].slot == slot && g_markers[i].peerGen == peerGen) return &g_markers[i];
        ++i;
    }
    return nullptr;
}

// HOST: the budgets of `slot` are its current occupant's: a new session generation starts them afresh.
void FollowOccupant(coop::net::Session* s, uint8_t slot) {
    const uint32_t gen = s->peerGenerationForSlot(slot);
    if (g_bucketPeerGen[slot] == gen) return;
    g_bucketPeerGen[slot] = gen;
    g_claimBucket[slot].Reset();
    g_replyBucket[slot].Reset();
}

// A message of the table to one peer.
bool SendTo(coop::net::Session* s, int toSlot, const std::wstring& key, uint8_t slot, uint8_t op, uint8_t gen,
            uint8_t reason, uint32_t rev = 0) {
    coop::net::DeviceClaimPayload p{};
    WireKeyFromString(key, p.key);
    p.slot = slot;
    p.op = op;
    p.gen = gen;
    p.reason = reason;
    p.rev = rev;
    return s->SendReliableToSlot(toSlot, coop::net::ReliableKind::DeviceClaim, &p, sizeof(p));
}

// HOST: a claim of a client the host refuses: counted, and answered with an op 4 within the slot's reply cap.
void Refuse(coop::net::Session* s, uint8_t senderSlot, const std::wstring& key, uint8_t reason) {
    claim_table::Note(dev::Seen::Refused, key, senderSlot, 0, reason);
    const auto now = coop::net::RefusalTally::Clock::now();
    g_refused.Note(senderSlot, claim_table::RefusalName(reason), now);
    // Only the rate refusal is unbounded (a client past its claim budget keeps claiming): it is answered within the
    // reply cap. Every other refusal follows a claim the budget admitted, so each is answered.
    if (reason == coop::net::claim_refusal::kRate && !g_replyBucket[senderSlot].Take(kReplyBudget, coop::net::NowMs())) {
        g_replyDropped.Note(senderSlot, "an op 4 reply over the reply cap", now);
        return;
    }
    SendTo(s, senderSlot, key, senderSlot, coop::net::claim_op::kRefused, 0, reason);
    NoteHostVerdict(key, senderSlot, coop::net::claim_op::kRefused, reason);
}

}  // namespace

namespace claim_table {

void Note(dev::Seen what, const std::wstring& key, uint8_t slot, uint8_t gen, uint8_t reason) {
    if (!g_observer) return;
    dev::Event e;
    e.what = what;
    e.key = key;
    e.slot = slot;
    e.gen = gen;
    e.reason = reason;
    g_observer(e);
}

// HOST: ask the holder of `key` to end its claim. A client has the class's bound to answer; the host's own claim is
// ended on the spot (it is the host's own record, and the bound applies to clients only).
// Divergence from MTA (CUnoccupiedVehicleSync.cpp:59-81, OverrideSyncer): MTA revokes the
// syncer at once; we ask, then end after a bound, because a claim guards an open screen or a write in flight.
// A row the host holds for a pinging peer (the desk FSM-hold) has no record here to end and no age cap to reach this:
// the desk's class has none, so an age-cap request cannot name it.
void RequestEnd(coop::net::Session* s, const std::wstring& key) {
    uint8_t slot = 0xFF;
    uint8_t gen = 0;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        auto it = g_rows.find(key);
        if (it == g_rows.end() || it->second.endPending) return;
        it->second.endPending = true;
        it->second.endPendingSince = Clock::now();
        slot = it->second.slot;
        gen = it->second.gen;
    }
    UE_LOGI("claims: asking slot %u to end '%ls' gen %u", static_cast<unsigned>(slot), key.c_str(),
            static_cast<unsigned>(gen));
    if (slot == LocalSlot()) {
        EndLocal(key);
    } else if (s->connected()) {
        SendTo(s, slot, key, slot, coop::net::claim_op::kEndRequest, gen, 0);
    }
    Note(dev::Seen::EndAsked, key, slot, gen, 0);
}

const char* RefusalName(uint8_t reason) {
    switch (reason) {
    case coop::net::claim_refusal::kClassCap: return "the key's class cap";
    case coop::net::claim_refusal::kRowCap: return "the peer's row cap";
    case coop::net::claim_refusal::kCooldown: return "cooldown";
    case coop::net::claim_refusal::kUnknownClass: return "no class for the key";
    case coop::net::claim_refusal::kRate: return "rate";
    default: return "refused";
    }
}

uint8_t Holder(const std::wstring& key) {
    std::lock_guard<std::mutex> lk(g_mutex);
    auto it = g_rows.find(key);
    return it == g_rows.end() ? uint8_t{0xFF} : it->second.slot;
}

uint8_t GenOf(const std::wstring& key) {
    std::lock_guard<std::mutex> lk(g_mutex);
    auto it = g_lastGen.find(key);
    return it == g_lastGen.end() ? uint8_t{0} : it->second.gen;
}

bool BusyByOther(const std::wstring& key, uint8_t mySlot, uint8_t* holder) {
    std::lock_guard<std::mutex> lk(g_mutex);
    auto it = g_rows.find(key);
    if (it == g_rows.end()) return false;
    if (holder) *holder = it->second.slot;
    return it->second.slot != mySlot;
}

void SendClaim(coop::net::Session* s, const std::wstring& key, uint8_t slot, uint8_t op, uint8_t gen, uint32_t rev) {
    coop::net::DeviceClaimPayload p{};
    WireKeyFromString(key, p.key);
    p.slot = slot;
    p.op = op;
    p.gen = gen;
    p.rev = rev;
    if (s->role() == coop::net::Role::Host) {
        s->SendReliable(coop::net::ReliableKind::DeviceClaim, &p, sizeof(p));  // broadcast
    } else {
        s->SendReliableToSlot(0, coop::net::ReliableKind::DeviceClaim, &p, sizeof(p));
    }
}

bool SendAnnounce(coop::net::Session* s, int toSlot, const std::wstring& key, uint32_t rev) {
    return SendTo(s, toSlot, key, coop::net::kAnnounceNoHolder, coop::net::claim_op::kRelease, 0, 0, rev);
}

GrantResult Grant(coop::net::Session* s, const std::wstring& key, uint8_t slot, GrantCause cause) {
    GrantResult r;
    uint8_t gen = 0;
    bool fresh = false;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        auto it = g_rows.find(key);
        if (it != g_rows.end()) {
            if (it->second.slot != slot) {
                r.holder = it->second.slot;
                r.holderGen = it->second.gen;
                return r;
            }
            // A second claim of the key by its holder (a retried send, a double edge) is no new grant: the row keeps
            // its generation, which names a grant, and its age, which the age cap counts. Only a new row, which
            // follows an End, takes the next generation. A physical claim still supersedes an FSM hold.
            if (cause == GrantCause::Claim && it->second.fsmHold) {
                it->second.fsmHold = false;
                it->second.grantedAt = Clock::now();
            }
            gen = it->second.gen;
        } else {
            // A new row: the refusals, in this order -- a key of no class or one its class's validator refuses, the
            // cooldown after the host asked this peer to end its claim of it, the class's cap, the peer's cap of rows.
            const auto now = Clock::now();
            const uint32_t peerGen = s ? s->peerGenerationForSlot(slot) : 0;
            // The drill's red arms (each never set in play): the check they name is skipped.
            static const bool refuseOff = coop::config::ResolveFlag(coop::config_registry::rows::claims_refuse_off);
            static const bool cooldownOff = coop::config::ResolveFlag(coop::config_registry::rows::claims_cooldown_off);
            static const bool rowCapOff = coop::config::ResolveFlag(coop::config_registry::rows::claims_rowcap_off);
            CC::Rule cls;
            if (!CC::Lookup(key, &cls) && !refuseOff) {
                r.refusal = coop::net::claim_refusal::kUnknownClass;
                return r;
            }
            if (cls.validate && !cls.validate(key.c_str(), slot)) {
                r.refusal = coop::net::claim_refusal::kUnknownClass;
                return r;
            }
            if (ActiveMarker(key, slot, peerGen, now) && !cooldownOff) {
                r.refusal = coop::net::claim_refusal::kCooldown;
                return r;
            }
            size_t rows = 0, inClass = 0;
            for (const auto& kv : g_rows) {
                if (kv.second.slot != slot) continue;
                ++rows;
                if (kv.second.hasClass && CC::SameClass(kv.second.cls, cls)) ++inClass;
            }
            if (cls.maxPerSlot != 0 && inClass >= cls.maxPerSlot) {
                r.refusal = coop::net::claim_refusal::kClassCap;
                return r;
            }
            if (rows >= kMaxRowsPerSlot && !rowCapOff) {
                r.refusal = coop::net::claim_refusal::kRowCap;
                return r;
            }
            Row row;
            row.slot = slot;
            row.gen = NextGen(key, now);
            row.peerGen = peerGen;
            row.grantedAt = now;
            row.hasClass = true;
            row.fsmHold = (cause == GrantCause::FsmHold);
            row.cls = cls;
            gen = row.gen;
            g_rows.emplace(key, row);
            fresh = true;
        }
    }
    r.granted = true;
    if (fresh) UE_LOGI("claims: %ls gen %u -> slot %u", key.c_str(), static_cast<unsigned>(gen),
                       static_cast<unsigned>(slot));
    // A physical grant of the desk supersedes an FSM-hold entry (the pinger sat back down): the entry is theirs now.
    if (cause == GrantCause::Claim && key == kDeskClaim) desk_fsm_hold::Clear();
    if (s && s->connected()) SendClaim(s, key, slot, coop::net::claim_op::kClaim, gen);
    if (fresh) Note(dev::Seen::Granted, key, slot, gen, 0);
    return r;
}

bool End(coop::net::Session* s, const std::wstring& key, EndWhy why) {
    Row row;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        auto it = g_rows.find(key);
        if (it == g_rows.end()) return false;
        row = it->second;
        g_rows.erase(it);
        const auto now = Clock::now();
        auto gen = g_lastGen.find(key);
        if (gen != g_lastGen.end()) gen->second.endedAt = now;
        // An end the host asked for: the holder's release after the request, or the bound's end.
        const bool asked = why == EndWhy::Bound || (why == EndWhy::Release && row.endPending);
        if (asked && row.cls.cooldownSec != 0) {
            // The peer is refused the key for the class's cooldown.
            Marker m;
            m.key = key;
            m.slot = row.slot;
            m.peerGen = row.peerGen;
            m.until = now + std::chrono::seconds(row.cls.cooldownSec);
            g_markers.push_back(std::move(m));
        }
    }
    UE_LOGI("claims: %ls -> free", key.c_str());
    // The class's revision of the key rides the free; asked outside the lock, as a provider may read the table.
    const uint32_t rev = row.cls.revisionOf ? row.cls.revisionOf(key.c_str()) : 0;
    if (why == EndWhy::Bound) {
        // The holder did not answer its end request: the host ends the claim and tells everyone. Divergence from MTA
        // (CUnoccupiedVehicleSync.cpp:59-81, StopSync): MTA revokes at once; the holder
        // was asked first and had endBoundSec, because a claim guards an open screen or a write in flight.
        UE_LOGI("claims: ended '%ls' gen %u for slot %u -- no release %u s after the end request", key.c_str(),
                static_cast<unsigned>(row.gen), static_cast<unsigned>(row.slot),
                static_cast<unsigned>(row.cls.endBoundSec));
        if (s && s->connected()) {
            SendClaim(s, key, row.slot, coop::net::claim_op::kEnded, row.gen, rev);
            NoteHostVerdict(key, row.slot, coop::net::claim_op::kEnded, 0);
        }
        Note(dev::Seen::EndedByBound, key, row.slot, row.gen, 0);
        return true;
    }
    if (why == EndWhy::KnockedDown) {
        UE_LOGI("claims: ended '%ls' gen %u for slot %u -- holder knocked down", key.c_str(),
                static_cast<unsigned>(row.gen), static_cast<unsigned>(row.slot));
        if (s && s->connected()) {
            SendClaim(s, key, row.slot, coop::net::claim_op::kEnded, row.gen, rev);
            NoteHostVerdict(key, row.slot, coop::net::claim_op::kEnded, 0);
        }
        Note(dev::Seen::Freed, key, row.slot, row.gen, 0);
        return true;
    }
    if (s && s->connected()) SendClaim(s, key, row.slot, coop::net::claim_op::kRelease, 0, rev);
    Note(dev::Seen::Freed, key, row.slot, row.gen, 0);
    return true;
}

void EndKnockedDown(coop::net::Session* s, const Clock::time_point* downSince) {
    if (!s || s->role() != coop::net::Role::Host || !downSince) return;
    std::vector<std::wstring> drop;
    const auto now = Clock::now();
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        if (g_rows.empty()) return;
        for (const auto& kv : g_rows) {
            const Row& row = kv.second;
            if (row.fsmHold || row.slot >= coop::net::kMaxPeers) continue;
            const Clock::time_point since = downSince[row.slot];
            if (since == Clock::time_point{}) continue;
            // End only a claim that pre-dated the knock-down or outlived the pose-vs-claim ordering window.
            if (row.grantedAt <= since || now - row.grantedAt >= std::chrono::milliseconds(500))
                drop.push_back(kv.first);
        }
    }
    for (const std::wstring& key : drop) End(s, key, EndWhy::KnockedDown);
}

bool TakeCooldownNotice(coop::net::Session* s, const std::wstring& key, uint8_t slot) {
    std::lock_guard<std::mutex> lk(g_mutex);
    Marker* m = ActiveMarker(key, slot, s ? s->peerGenerationForSlot(slot) : 0, Clock::now());
    if (!m || m->said) return false;
    m->said = true;
    return true;
}

// HOST: a row older than its class's age cap is asked to end; a client's row whose end request the holder has not
// answered within the class's bound is ended. Cheap while the table is empty or no row has a limit.
void HostTick(coop::net::Session* s) {
    if (!s || s->role() != coop::net::Role::Host) return;
    struct Act {
        std::wstring key;
        bool ask;
        uint8_t slot;
        uint8_t gen;
    };
    // The drill's red arm (never set in play): the bound's scheduled end runs and does not end the row.
    static const bool boundOff = coop::config::ResolveFlag(coop::config_registry::rows::claims_bound_off);
    std::vector<Act> acts;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        if (g_rows.empty()) return;
        const auto now = Clock::now();
        for (const auto& kv : g_rows) {
            const Row& row = kv.second;
            if (!row.hasClass) continue;
            if (!row.endPending) {
                if (row.cls.ageCapSec != 0 && now - row.grantedAt >= std::chrono::seconds(row.cls.ageCapSec))
                    acts.push_back({kv.first, true, row.slot, row.gen});
            } else if (row.slot != LocalSlot() &&
                       now - row.endPendingSince >= std::chrono::seconds(row.cls.endBoundSec)) {
                acts.push_back({kv.first, false, row.slot, row.gen});
            }
        }
    }
    for (const Act& a : acts) {
        if (a.ask) {
            RequestEnd(s, a.key);
            Note(dev::Seen::CapFired, a.key, a.slot, a.gen, 0);
            continue;
        }
        if (!boundOff) End(s, a.key, EndWhy::Bound);
        Note(dev::Seen::BoundFired, a.key, a.slot, a.gen, 0);
    }
}

// CLIENT: the host's verdict names `slot` the holder of `key`.
void MirrorSet(const std::wstring& key, uint8_t slot, uint8_t gen) {
    std::lock_guard<std::mutex> lk(g_mutex);
    Row& row = g_rows[key];
    row.slot = slot;
    row.gen = gen;
}

// CLIENT: the host's verdict frees `key` when `slot` still holds it.
void MirrorFree(const std::wstring& key, uint8_t slot) {
    std::lock_guard<std::mutex> lk(g_mutex);
    auto it = g_rows.find(key);
    if (it != g_rows.end() && it->second.slot == slot) g_rows.erase(it);
}

void ForgetSlot(uint8_t slot) {
    // The slot's budgets follow its occupant's session generation (FollowOccupant), so they need no reset here.
    std::lock_guard<std::mutex> lk(g_mutex);
    for (size_t i = 0; i < g_markers.size();) {
        if (g_markers[i].slot == slot) g_markers.erase(g_markers.begin() + static_cast<std::ptrdiff_t>(i));
        else ++i;
    }
}

void FlushTally() {
    const auto now = coop::net::RefusalTally::Clock::now();
    g_malformed.Flush(now);
    g_refused.Flush(now);
    g_replyDropped.Flush(now);
}

void Clear() {
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        g_rows.clear();
        g_lastGen.clear();
        g_markers.clear();
    }
    g_heldRows.clear();
    for (auto& b : g_claimBucket) b.Reset();
    for (auto& b : g_replyBucket) b.Reset();
    for (uint32_t& g : g_bucketPeerGen) g = 0;
    g_malformed.Clear();
    g_refused.Clear();
    g_replyDropped.Clear();
}

}  // namespace claim_table

namespace {

// HOST: arbitrate a claim or release request and broadcast the verdict.
void OnHostClaim(coop::net::Session* s, const coop::net::DeviceClaimPayload& p, const std::wstring& key,
                 uint8_t senderSlot) {
    // Arbitration. Trust the transport sender slot, not the payload slot (a client cannot claim
    // on another's behalf).
    if (senderSlot < 1 || senderSlot >= coop::net::kMaxPeers) {
        UE_LOGW("device_occupancy: claim from invalid senderSlot=%u -- dropping",
                static_cast<unsigned>(senderSlot));
        return;
    }
    FollowOccupant(s, senderSlot);
    if (p.op == coop::net::claim_op::kClaim) {
        // A peer past its budget of claims is refused before the table is read; its releases are never dropped.
        static const bool bucketOff = coop::config::ResolveFlag(coop::config_registry::rows::claims_bucket_off);  // the drill's red
        if (!bucketOff && !g_claimBucket[senderSlot].Take(kClaimBudget, coop::net::NowMs())) {
            Refuse(s, senderSlot, key, coop::net::claim_refusal::kRate);
            return;
        }
        const claim_table::GrantResult g =
            claim_table::Grant(s, key, senderSlot, claim_table::GrantCause::Claim);  // broadcasts the verdict (acks the winner)
        if (g.granted) {
            UE_LOGI("device_occupancy: HOST grants '%ls' to slot %u",
                    key.c_str(), static_cast<unsigned>(senderSlot));
        } else if (g.refusal != coop::net::claim_refusal::kNone) {
            Refuse(s, senderSlot, key, g.refusal);
        } else {
            // Held by someone else: a point-to-point loss notice to the requester only (the
            // table is unchanged for everyone else), and the key's lane hears the loser's verdict.
            UE_LOGI("device_occupancy: HOST denies '%ls' to slot %u (held by %u)",
                    key.c_str(), static_cast<unsigned>(senderSlot),
                    static_cast<unsigned>(g.holder));
            SendTo(s, senderSlot, key, g.holder, coop::net::claim_op::kClaim, g.holderGen, 0);
            NoteHostVerdict(key, senderSlot, coop::net::claim_op::kClaim, 0);
        }
    } else if (claim_table::Holder(key) == senderSlot) {
        UE_LOGI("device_occupancy: slot %u released '%ls'",
                static_cast<unsigned>(senderSlot), key.c_str());
        claim_table::End(s, key, claim_table::EndWhy::Release);  // broadcasts the release
    }
}

// CLIENT: a free of `key` (an op 0 or 3, or the host's announce) is told to the registered FreeRevFns when the key's class
// has a revision provider; for a class without one the rev is zero and nobody keeps it.
void HearRev(const std::wstring& key, uint32_t rev, uint8_t endingSlot) {
    CC::Rule cls;
    if (CC::Lookup(key, &cls) && cls.revisionOf) NoteFreeRev(key, rev, endingSlot);
}

// CLIENT: mirror the host's verdicts.
void OnClientVerdict(const coop::net::DeviceClaimPayload& p, const std::wstring& key, uint8_t senderSlot) {
    // The client mirrors the host's verdicts. Trust-gated to the host (slot 0): claims are never
    // client-relayed, so any other sender is bogus.
    if (senderSlot != 0) {
        UE_LOGW("device_occupancy: DeviceClaim from non-host senderSlot=%u -- dropping",
                static_cast<unsigned>(senderSlot));
        return;
    }
    const uint8_t mySlot = LocalSlot();
    switch (p.op) {
    case coop::net::claim_op::kClaim:
        claim_table::MirrorSet(key, p.slot, p.gen);
        claim_table::Note(dev::Seen::MirroredHere, key, p.slot, p.gen, 0);
        if (p.slot == mySlot) {
            NoteGrant(key, p.gen);  // the echo of this peer's own claim: the grant's generation
            claim_table::Note(dev::Seen::Echoed, key, p.slot, p.gen, 0);
        } else {
            // The verdict names another slot while this peer holds the key: it lost the race.
            Lose(key, LoseWhy::Race, p.slot);
        }
        break;
    case coop::net::claim_op::kRelease:
        // The host's announce of a revision is no row's end: the mirror is untouched and FreedHere does not fire.
        if (p.slot != coop::net::kAnnounceNoHolder) {
            claim_table::MirrorFree(key, p.slot);
            claim_table::Note(dev::Seen::FreedHere, key, p.slot, 0, 0);
        }
        HearRev(key, p.rev, p.slot);
        break;
    case coop::net::claim_op::kEndRequest: {
        // The host asks the holder to end the claim of that generation; a claim of another generation is not the
        // one the host means. A drill's client may ignore it, so the host's bound has to end the claim.
        static const bool ignoreEnd = coop::config::ResolveFlag(coop::config_registry::rows::claims_ignore_end);
        if (ignoreEnd) UE_LOGI("device_occupancy: end request for '%ls' gen %u ignored -- claims_ignore_end", key.c_str(),
                               static_cast<unsigned>(p.gen));
        else if (GenIs(key, p.gen)) EndLocal(key);
        else UE_LOGI("device_occupancy: end request for '%ls' gen %u ignored -- not this peer's claim",
                     key.c_str(), static_cast<unsigned>(p.gen));
        break;
    }
    case coop::net::claim_op::kEnded:
        claim_table::MirrorFree(key, p.slot);
        HearRev(key, p.rev, p.slot);
        if (p.slot == mySlot && GenIs(key, p.gen)) {
            claim_table::Note(dev::Seen::EndedHere, key, p.slot, p.gen, 0);
            Lose(key, LoseWhy::EndedByHost, 0xFF, p.reason);
        }
        break;
    case coop::net::claim_op::kRefused:
        Refused(key, p.reason);
        break;
    default:
        break;
    }
}

// CLIENT, test-only: the row waits when the gate says no, or while an earlier row of its key waits (one key's rows apply in
// the order they came). True: held. Called only with a gate set.
bool HoldRow(const coop::net::DeviceClaimPayload& p, const std::wstring& key, uint8_t senderSlot) {
    bool behind = false;
    for (const HeldRow& h : g_heldRows) behind = behind || h.key == key;
    const bool may = g_mirrorGate(key.c_str(), 0, true);
    if (may && !behind) return false;
    g_heldRows.push_back(HeldRow{p, key, senderSlot, coop::net::NowMs()});
    return true;
}

}  // namespace

void TickHeldRows() {
    if (g_heldRows.empty()) return;
    const uint64_t now = coop::net::NowMs();
    for (size_t i = 0; i < g_heldRows.size();) {
        bool blocked = false;
        for (size_t j = 0; j < i; ++j) blocked = blocked || g_heldRows[j].key == g_heldRows[i].key;
        if (blocked || (g_mirrorGate && !g_mirrorGate(g_heldRows[i].key.c_str(),
                                                        static_cast<uint32_t>(now - g_heldRows[i].arrivedMs), false))) {
            ++i;
            continue;
        }
        const HeldRow row = g_heldRows[i];
        g_heldRows.erase(g_heldRows.begin() + static_cast<std::ptrdiff_t>(i));
        OnClientVerdict(row.p, row.key, row.senderSlot);
    }
}

void OnReliable(const coop::net::DeviceClaimPayload& p, uint8_t senderSlot) {
    auto* s = ActiveSession();
    if (!s) return;
    const std::wstring key = StringFromWireKey(p.key);
    if (key.empty()) return;

    // The announce of a revision is the host's alone, on either role's receive edge.
    if (p.op == coop::net::claim_op::kRelease && p.slot == coop::net::kAnnounceNoHolder && senderSlot != 0) {
        g_malformed.Note(senderSlot, "an announce only the host sends", coop::net::RefusalTally::Clock::now());
        return;
    }

    if (s->role() == coop::net::Role::Host) {
        // A client may send a claim or a release; the other ops are the host's.
        if (p.op != coop::net::claim_op::kClaim && p.op != coop::net::claim_op::kRelease) {
            g_malformed.Note(senderSlot, p.op <= coop::net::claim_op::kRefused ? "an op only the host sends"
                                                                                : "an op that does not exist",
                             coop::net::RefusalTally::Clock::now());
            return;
        }
        OnHostClaim(s, p, key, senderSlot);
        return;
    }
    if (p.op > coop::net::claim_op::kRefused) return;
    if (g_mirrorGate && HoldRow(p, key, senderSlot)) return;

    OnClientVerdict(p, key, senderSlot);
}

uint8_t HolderOf(const wchar_t* key) { return claim_table::Holder(key); }

void RequestEnd(const wchar_t* key) {
    auto* s = ActiveSession();
    if (s && key && s->role() == coop::net::Role::Host) claim_table::RequestEnd(s, key);
}

namespace dev {

void SetObserver(ObserverFn fn) { g_observer = fn; }

void SetMirrorGate(MirrorGateFn fn) { g_mirrorGate = fn; }

}  // namespace dev

void QueueConnectBroadcastForSlot(int peerSlot) {
    auto* s = ActiveSession();
    if (!s || s->role() != coop::net::Role::Host) return;
    struct Item {
        std::wstring key;
        uint8_t slot;
        uint8_t gen;
    };
    std::vector<Item> items;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        items.reserve(g_rows.size());
        for (auto& kv : g_rows) items.push_back({kv.first, kv.second.slot, kv.second.gen});
    }
    // The content drill's red (never set in play): the replay leaves out the whiteboard's keys.
    static const bool skipBoards = coop::config::ResolveFlag(coop::config_registry::rows::content_claimjoin_off);
    for (auto& it : items) {
        if (skipBoards && it.key.compare(0, 3, L"wb_") == 0) continue;
        SendTo(s, peerSlot, it.key, it.slot, coop::net::claim_op::kClaim, it.gen, 0);
    }
    if (!items.empty())
        UE_LOGI("device_occupancy: connect-snapshot -- %zu live claim(s) to slot %d",
                items.size(), peerSlot);
}

void OnDisconnectForSlot(int slot) {
    auto* s = ActiveSession();
    desk_fsm_hold::ForgetSlot(slot);
    if (slot >= 0 && slot < coop::net::kMaxPeers) claim_table::ForgetSlot(static_cast<uint8_t>(slot));
    std::vector<std::wstring> dropped;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        for (auto& kv : g_rows)
            if (kv.second.slot == static_cast<uint8_t>(slot)) dropped.push_back(kv.first);
    }
    if (dropped.empty()) return;
    UE_LOGI("device_occupancy: slot %d left -- released %zu claim(s)", slot, dropped.size());
    const bool host = s && s->role() == coop::net::Role::Host;
    for (auto& key : dropped) {
        if (host) claim_table::End(s, key, claim_table::EndWhy::Leaver);  // the host also broadcasts the release
        else claim_table::MirrorFree(key, static_cast<uint8_t>(slot));
    }
}

}  // namespace coop::device_occupancy
// coop/interactables/meadow_db_sync.cpp -- see coop/interactables/meadow_db_sync.h. A
// content-hash multiset shadow over the saved signals, taken of the database the first time the lane
// needs it and reconciled at the exit of every body that writes the database; id-preserving reflected addSignal and
// removeSignal applies; tombstone counts. The per-slot join seed is meadow_db_join.cpp's, sharing the
// waiting lines through meadow_db_internal.h. An apply and its shadow update are game-thread-atomic per
// line. The client lane sends nothing until its own world-ready announce.

#include "coop/interactables/meadow_db_sync.h"

#include "coop/net/blob_chunks.h"
#include "coop/net/session.h"
#include "coop/player/slot_mask.h"
#include "coop/player/row_author.h"
#include "coop/row_pen/row_pen.h"
#include "coop/interactables/meadow_db_hash.h"
#include "coop/interactables/meadow_db_internal.h"
#include "coop/interactables/meadow_db_writers.h"
#include "coop/interactables/signal_wire.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/desk/meadow_store.h"
#include "ue_wrap/desk/signal_dynamic.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <map>
#include <vector>

namespace coop::meadow_db_sync {
namespace {

namespace MH = coop::meadow_db_hash;
namespace MS = ue_wrap::meadow_store;
namespace SD = ue_wrap::signal_dynamic;
namespace sg = ue_wrap::script_gate;
using Clock = std::chrono::steady_clock;

std::atomic<coop::net::Session*> g_session{nullptr};

constexpr auto kRetryInterval = std::chrono::milliseconds(1000);
// Parked lines replayed at a stretch's first tick, that many more at each next: an order line re-reads the database.
constexpr size_t kDrainPerTick = 16;
constexpr auto kAssemblyTTL   = std::chrono::seconds(20);

// The database's writers are coop/interactables/meadow_db_writers'. Each body's entry takes the shadow if
// the lane has none of this database yet, and its exit sends what it changed.

// The lane's own verb calls in progress (game thread). Its applies run the same verbs a player does, and
// keep the shadow themselves in the same callback, so a writer's exit inside one sends nothing. A scope
// in our own frame, which every path out of the call unwinds.
int g_applyDepth = 0;
struct ApplyScope {
    ApplyScope() { ++g_applyDepth; }
    ~ApplyScope() { --g_applyDepth; }
    ApplyScope(const ApplyScope&) = delete;
    ApplyScope& operator=(const ApplyScope&) = delete;
};

// The shadow: the broadcast-acknowledged multiset, of the database whose save object `g_primedIn` holds.
std::map<uint64_t, int32_t> g_shadow;   // ContentHash -> count
bool g_primed = false;
uint64_t g_primeCount = 0;              // shadows taken this session: a writer's exit tells its own apart
bool g_primeMissed = false;             // a writer entered while the database could not be read
ue_wrap::CachedObjRef g_primedIn;
uint64_t g_opCounter = 0;               // GT-monotonic line-author counter

// Order as state: the sort order is synced. The baseline is the sequence every peer will hold once
// the lines authored so far reach it -- each receiver takes a delete's first row of that content out and
// puts an append at the tail -- so an order line goes exactly when this peer's own order differs from it.
// Convergence is host-canonical: client lines are host-terminal, the host applies last-writer-wins and
// broadcasts its canonical, and clients apply host-authored lines only.
std::vector<uint64_t> g_orderBase;
coop::blob_chunks::Assembler g_orderAsm;

// Pending: authored lines whose send failed, and a pre-ready client's organic lines.
using internal::Pending;
std::vector<Pending> g_pending;

bool g_orderPending = false;  // an order change detected but not yet sent/broadcast

// The order owed where the baseline cannot see it, host only. After this host applies a client's line,
// every peer is owed its canonical: the author placed its row where its own lines left it, which this
// host cannot see -- two peers adding within one round trip end in opposite orders, each matching its
// own baseline. And a joiner is owed the canonical its seed held behind waiting lines, or whose send was
// refused: this host's own order already matches its baseline, so nothing else would send it. The retry
// sends both once no line waits.
bool     g_owedAll = false;
coop::players::SlotMask g_owedSlots;

// [dev] DebugHoldAppends: this peer's appends wait as a refused send's do, so the selftest can put a row
// on this peer that no other peer has seen yet.
bool g_debugHoldAppends = false;
// [dev] DebugAway: this peer's database reads as away, as in a travel, so the selftest can send it lines
// that must wait.
bool g_debugAway = false;
bool g_awaySaid = false;  // the lines waiting for the database, said once an episode
bool g_wasParking = false;  // last tick, lines waited for the database or it was away: held deletes stood still
size_t g_drained = 0;       // parked lines replayed since the pen last emptied, said when it empties

// The lane's pen. Its lines wait out a travel between gamemodes, the database or the laptop widget away; a
// travel's worth of edits is a handful, far inside the pen's bounds.
const char* WhyWaits() { return "the database is away"; }
coop::row_pen::RowPen g_pen{"meadow_db", &WhyWaits};

coop::blob_chunks::Assembler g_assembler;
uint32_t g_nextSeq = 1;
Clock::time_point g_nextRetry{};

// Session totals, logged once a minute while any is not zero.
uint64_t g_cAppendsSent = 0, g_cDeletesSent = 0, g_cAppendsApplied = 0,
         g_cDeletesApplied = 0, g_cTombConsumed = 0, g_cSeedLines = 0,
         g_cOrderSent = 0, g_cOrderApplied = 0, g_cCanonicalSent = 0;
Clock::time_point g_nextStats{};

coop::meadow_db_sync::ApplyObserver g_applyObserver = nullptr;  // [dev] the selftest's
void NotifyApplied() {
    if (g_applyObserver) g_applyObserver();
}

// Helpers.

using internal::IsHost;

// The client lane is mute until its own world-ready announce: a pre-ready client line reaching
// the host before the flip rides the seed back as a duplicate. The host is always ready.
bool CanSend() {
    return IsHost() || coop::net_pump::HasAnnouncedWorldReady();
}

int32_t SumShadow() {
    int32_t n = 0;
    for (const auto& [h, c] : g_shadow) n += c;
    return n;
}

// The net pending effect on the local store against the shadow: an append +1, a delete -1.
int32_t PendingNetAll() {
    int32_t n = 0;
    for (const auto& p : g_pending) n += p.isDelete ? -1 : 1;
    return n;
}

// Whether a line of this row's content still waits. A later line of the row goes behind it: a delete
// that overtook its row's append would find nothing and leave a tombstone the append then dies on, so no
// peer would hold the row while the author's shadow counted it.
bool RowWaits(uint64_t hash) {
    for (const auto& p : g_pending)
        if (p.hash == hash) return true;
    return false;
}

void EraseFirst(std::vector<uint64_t>& seq, uint64_t hash) {
    for (auto it = seq.begin(); it != seq.end(); ++it) {
        if (*it == hash) { seq.erase(it); return; }
    }
}

void LogDigest(const char* why) {
    uint64_t sum = 0;
    int32_t n = 0;
    for (const auto& [h, c] : g_shadow) {
        n += c;
        sum += h * static_cast<uint64_t>(c);  // wrapping, order-independent
    }
    UE_LOGI("meadow_db: digest n=%d sum=%016llx (%s)",
            n, static_cast<unsigned long long>(sum), why);
}

// The shadow is taken of one database, the first time the lane needs it: a writer's entry, a line to
// apply, a retry. The database lives on the save object the gamemode takes from the game instance, so a
// travel keeps it, and with it the shadow, the waiting lines and the tombstones; while no gamemode holds
// it, as in a travel, the lane waits and drops nothing. A new save object -- a load, a rehost -- is a new
// database, taken again, and the lines still waiting in the old one go with it; a joiner's seed carries
// what they would have.
bool EnsurePrimed() {
    void* db = MS::EnsureResolved() ? MS::Database() : nullptr;
    if (g_primed && db && g_primedIn.Is(db)) return true;
    if (!db) return false;
    if (g_primed) {
        const size_t outgoing = g_pending.size(), held = g_pen.HeldDeletes();
        const size_t parked = g_pen.Clear();
        UE_LOGI("meadow_db: a new database -- the shadow, %zu waiting line(s), %zu held delete(s) and %zu parked "
                "line(s) dropped", outgoing, held, parked);
        g_awaySaid = false;
        g_drained = 0;
        internal::DropOwedSeeds();
        g_primed = false;
        g_shadow.clear();
        g_pending.clear();
        g_orderBase.clear();
        g_orderPending = false;
        g_owedAll = false;
        g_owedSlots.ClearAll();
    }
    if (!MH::HashStore(g_shadow, &g_orderBase)) return false;
    g_primedIn.Set(db);
    g_primed = true;
    ++g_primeCount;
    UE_LOGI("meadow_db: shadow primed at %zu row(s)", g_orderBase.size());
    LogDigest("prime");
    return true;
}

// Whether this peer's database or its laptop widget is away -- a travel between the gamemode that held them
// and the next: an inbound line waits in the pen instead of applying. The lane says it itself, so the
// store's widget test is the quiet one.
bool Away() {
    return g_debugAway || !EnsurePrimed() || !MS::Widget(/*quiet*/ true);
}

// An inbound line into the pen, while the database is away or lines already wait there, so none overtakes
// another.
void ParkLine(row_pen::Kind kind, std::vector<uint8_t>&& blob, uint64_t hash, const row_pen::Author& author) {
    if (!g_pen.Park(kind, std::move(blob), hash, author)) return;
    if (g_awaySaid) return;
    g_awaySaid = true;
    UE_LOGI("meadow_db: the database is away -- the lane's inbound lines wait for it");
}

bool Parking() {
    return g_pen.Parked() > 0 || Away();
}

// Send paths; the shadow advances only on successful delivery.

bool SendAppendBroadcast(coop::net::Session* s, const std::vector<uint8_t>& blob) {
    return coop::blob_chunks::SendBlob(
        s, coop::net::ReliableKind::MeadowAppend, g_nextSeq++, blob);
}

bool SendDeleteBroadcast(coop::net::Session* s, uint64_t hash) {
    coop::net::ContentHashPayload p{hash};
    return s->SendReliable(coop::net::ReliableKind::MeadowDelete, &p, sizeof(p));
}

using internal::SendOrder;

// Author one line: try to send now; on failure (or a muted pre-ready client) queue it as
// pending. The shadow advances only on success; the order baseline at once, since every
// peer will apply the line in its turn.
void AuthorLine(coop::net::Session* s, uint64_t hash, bool isDelete,
                const std::vector<uint8_t>& blob) {
    ++g_opCounter;
    if (isDelete) EraseFirst(g_orderBase, hash);
    else g_orderBase.push_back(hash);
    const bool sendable = s && s->connected() && CanSend() && !(g_debugHoldAppends && !isDelete) && !RowWaits(hash);
    bool sent = false;
    if (sendable) {
        sent = isDelete ? SendDeleteBroadcast(s, hash)
                        : SendAppendBroadcast(s, blob);
    }
    if (sent) {
        if (isDelete) {
            auto it = g_shadow.find(hash);
            if (it != g_shadow.end() && --it->second <= 0) g_shadow.erase(it);
            ++g_cDeletesSent;
        } else {
            ++g_shadow[hash];
            ++g_cAppendsSent;
        }
    } else {
        Pending p;
        p.hash = hash;
        p.isDelete = isDelete;
        p.bornOp = g_opCounter;
        if (!isDelete) p.blob = blob;
        g_pending.push_back(std::move(p));
    }
}

// The order line, when the order every peer will hold is not this peer's: the host's goes to every
// peer, a client's to the host, which answers with its own. The FIFO guard: an order line that
// references a hash whose append or delete is still pending would overtake it on the wire (the Default lane
// orders only what was handed to the transport), the receiver would skip the unknown hash and the
// late append would land at the tail, a permanent per-peer divergence -- so it waits for the queue to
// empty. A send failure leaves the baseline old, so the retry sends it.
void SendOrderIfDiffers(coop::net::Session* s, const std::vector<uint64_t>& seq) {
    if (seq == g_orderBase && !g_owedAll) {
        g_orderPending = false;
    } else if (!s || !s->connected()) {
        g_orderBase = seq;  // nobody to tell; a joiner gets the save and the seed
        g_orderPending = false;
        g_owedAll = false;
    } else if (!g_pending.empty() || !CanSend() || !SendOrder(s, seq, IsHost() ? -1 : 0)) {
        g_orderPending = true;
    } else {
        const bool canonical = g_owedAll;  // owed to every peer, whether or not this host's order moved
        g_orderBase = seq;
        g_orderPending = false;
        if (IsHost()) {
            g_owedAll = false;
            g_owedSlots.ClearAll();  // every ready slot has it now
        }
        ++(canonical ? g_cCanonicalSent : g_cOrderSent);
        UE_LOGI("meadow_db: %s %s (n=%zu)", canonical ? "canonical order" : "order",
                IsHost() ? "sent to every peer" : "sent to the host", seq.size());
    }
}

// The seeds' orders still owed, each to its slot, once no line waits.
void SendOwedOrders(coop::net::Session* s, const std::vector<uint64_t>& seq) {
    if (g_owedSlots.None() || !g_pending.empty() || g_pen.Parked() > 0 || !s || !s->connected()) return;
    for (int slot = 1; slot < coop::net::kMaxPeers; ++slot) {
        if (!g_owedSlots.Has(slot) || !SendOrder(s, seq, slot)) continue;
        g_owedSlots.Clear(slot);
        ++g_cCanonicalSent;
        UE_LOGI("meadow_db: the seed's canonical order sent to slot %d (n=%zu)", slot, seq.size());
    }
}

// What the writer bodies changed since the shadow, sent: each row that went a delete, each that came an
// append in the database's own order, then the order line when the order every peer will hold after
// those lines is not this peer's. Game thread.
void Reconcile(coop::net::Session* s) {
    if (!EnsurePrimed()) return;
    std::map<uint64_t, int32_t> cur;
    std::vector<uint64_t> seq;
    if (!MH::HashStore(cur, &seq)) {
        UE_LOGW("meadow_db: the database could not be read after a writer -- its change goes with the next one");
        return;
    }
    // What every peer will hold: the shadow with the lines still waiting to go.
    std::map<uint64_t, int32_t> target = g_shadow;
    for (const auto& p : g_pending) target[p.hash] += p.isDelete ? -1 : 1;
    static const std::vector<uint8_t> kNoBlob;
    for (const auto& [h, c] : target) {
        const auto it = cur.find(h);
        for (int32_t drop = c - (it == cur.end() ? 0 : it->second); drop > 0; --drop)
            AuthorLine(s, h, /*isDelete=*/true, kNoBlob);
    }
    std::map<uint64_t, int32_t> want;
    for (const auto& [h, c] : cur) {
        const auto it = target.find(h);
        const int32_t w = c - (it == target.end() ? 0 : it->second);
        if (w > 0) want[h] = w;
    }
    for (size_t i = 0; i < seq.size() && !want.empty(); ++i) {
        const auto it = want.find(seq[i]);
        if (it == want.end()) continue;
        SD::Row r;
        if (!MS::ReadRow(static_cast<int32_t>(i), r)) {
            UE_LOGW("meadow_db: row %zu unreadable after a writer -- its append goes with the next one", i);
            continue;
        }
        AuthorLine(s, seq[i], /*isDelete=*/false, coop::signal_wire::Serialize(r));
        if (--it->second == 0) want.erase(it);
    }
    // A persistent mismatch after the reconcile is a real bug; every exit is instrumented.
    const int32_t post = SumShadow() + PendingNetAll();
    if (post != static_cast<int32_t>(seq.size()))
        UE_LOGW("meadow_db: shadow/store mismatch persists after reconcile "
                "(store %zu vs shadow+pending %d)", seq.size(), post);
    else
        LogDigest("writer");
    SendOrderIfDiffers(s, seq);
}

// Outside a session the gate runs only for a dev probe that holds it; the lane takes no part there.
coop::net::Session* RunningSession() {
    auto* s = g_session.load(std::memory_order_acquire);
    return (s && s->running()) ? s : nullptr;
}

sg::Verdict OnWriterPre(const sg::Call&) {
    if (g_applyDepth > 0 || !RunningSession()) return sg::Verdict::Run;
    g_primeMissed = !EnsurePrimed();
    // At a writer's entry the shadow and the waiting lines add up to the database, unless a change came
    // outside the watched writers' bodies -- a fault or another watcher's Cancel skips a writer's exit.
    // Said here; this body's exit sends that change with its own.
    const int32_t n = g_primeMissed ? -1 : MS::Count();
    if (n >= 0 && n != SumShadow() + PendingNetAll())
        UE_LOGW("meadow_db: the database holds %d row(s) at a writer's entry where the lane accounts for %d -- "
                "a change came outside the watched writers", n, SumShadow() + PendingNetAll());
    return sg::Verdict::Run;
}

void OnWriterPost(const sg::Call&) {
    if (g_applyDepth > 0) return;  // the lane's own apply keeps its shadow in the same callback
    coop::net::Session* s = RunningSession();
    if (!s) return;
    if (g_primeMissed) {
        // The entry found no database. A shadow of this one kept from before the writer still diffs its
        // change; a shadow first taken now already holds the change, and no peer is told.
        g_primeMissed = false;
        const uint64_t before = g_primeCount;
        if (!EnsurePrimed() || g_primeCount != before) {
            UE_LOGW("meadow_db: a writer ran before the lane had this database -- its change is not sent");
            return;
        }
    }
    Reconcile(s);
}

// Retry the queued lines. Unmasked entries retry as plain broadcasts (the channel-refused
// shape); masked entries deliver per slot to every ready slot not yet covered, since the seed
// already served the masked ones.
void RetryPending(coop::net::Session* s) {
    if (!s || !s->connected() || !CanSend()) return;
    std::vector<uint64_t> stuck;  // rows with a line still waiting ahead: their later lines wait too
    for (auto it = g_pending.begin(); it != g_pending.end();) {
        Pending& p = *it;
        if ((g_debugHoldAppends && !p.isDelete) ||
            std::find(stuck.begin(), stuck.end(), p.hash) != stuck.end()) {
            stuck.push_back(p.hash);
            ++it;
            continue;
        }
        bool done = false;
        if (p.excludeMask.None()) {
            done = p.isDelete ? SendDeleteBroadcast(s, p.hash)
                              : SendAppendBroadcast(s, p.blob);
        } else {
            bool allCovered = true;
            for (int slot = 1; slot < coop::net::kMaxPeers; ++slot) {
                if (p.excludeMask.Has(slot) || p.sentMask.Has(slot)) continue;
                if (!s->IsSlotWorldReady(slot)) continue;
                bool ok;
                if (p.isDelete) {
                    coop::net::ContentHashPayload cp{p.hash};
                    ok = s->SendReliableToSlot(slot, coop::net::ReliableKind::MeadowDelete,
                                               &cp, sizeof(cp));
                } else {
                    ok = coop::blob_chunks::SendBlobToSlot(
                        s, slot, coop::net::ReliableKind::MeadowAppend, g_nextSeq++, p.blob);
                }
                if (ok) p.sentMask.Set(slot);
                else allCovered = false;
            }
            done = allCovered;
        }
        if (done) {
            if (p.isDelete) {
                auto sh = g_shadow.find(p.hash);
                if (sh != g_shadow.end() && --sh->second <= 0) g_shadow.erase(sh);
                ++g_cDeletesSent;
            } else {
                ++g_shadow[p.hash];
                ++g_cAppendsSent;
            }
            it = g_pending.erase(it);
        } else {
            stuck.push_back(p.hash);
            ++it;
        }
    }
}

// Apply paths, wire to store; the shadow is updated in the same game-thread callback.

void ApplyAppendBlob(const std::vector<uint8_t>& blob, uint8_t senderSlot) {
    const uint64_t hash = coop::signal_wire::ContentHash(blob);
    SD::Row row;
    if (!coop::signal_wire::Deserialize(blob, row)) {
        UE_LOGW("meadow_db: malformed row blob from slot %u -- dropped",
                static_cast<unsigned>(senderSlot));
        return;
    }
    // An outstanding delete beats the append, the race cover.
    if (g_pen.ConsumeDelete(hash)) {
        ++g_cTombConsumed;
        UE_LOGI("meadow_db: append from slot %u consumed by an outstanding delete "
                "(hash %016llx)", static_cast<unsigned>(senderSlot),
                static_cast<unsigned long long>(hash));
        return;
    }
    bool added;
    {
        ApplyScope scope;
        added = MS::ApplyAddSignal(row);
    }
    if (added) {
        ++g_shadow[hash];
        g_orderBase.push_back(hash);  // addSignal appends at the tail on every peer
        if (IsHost()) g_owedAll = true;  // a client's line: its author's order is not this host's to see
        ++g_cAppendsApplied;
        UE_LOGI("meadow_db: applied append from slot %u ('%ls' lvl %d)",
                static_cast<unsigned>(senderSlot), row.name.c_str(), row.level);
        LogDigest("apply-append");
        NotifyApplied();
    } else {
        UE_LOGW("meadow_db: addSignal apply FAILED for slot %u ('%ls') -- row lost",
                static_cast<unsigned>(senderSlot), row.name.c_str());
    }
}

// True when the delete resolved and applied, the shadow decremented.
bool ApplyDeleteByHash(uint64_t hash) {
    if (Away() || g_shadow.count(hash) == 0) return false;  // the store's own look below hashes every row
    const int32_t idx = MH::IndexOf(hash);
    if (idx < 0) return false;
    bool removed;
    {
        ApplyScope scope;
        removed = MS::ApplyRemoveSignal(idx);
    }
    if (!removed) return false;
    auto it = g_shadow.find(hash);
    if (it != g_shadow.end() && --it->second <= 0) g_shadow.erase(it);
    EraseFirst(g_orderBase, hash);  // the first row of that content, as every receiver takes it
    if (IsHost()) g_owedAll = true;  // a client's line: its author's order is not this host's to see
    ++g_cDeletesApplied;
    UE_LOGI("meadow_db: applied delete (row %d, hash %016llx)",
            idx, static_cast<unsigned long long>(hash));
    LogDigest("apply-delete");
    NotifyApplied();
    return true;
}

// Apply an order line: permute the rows to the target sequence and run the game's own list
// rebuild. Clients accept host lines only; the host applies any peer's line last-writer-wins
// and broadcasts its canonical (echo-proof: the baseline updates in the same callback).
void ApplyOrderBlob(const std::vector<uint8_t>& blob, uint8_t senderSlot) {
    std::vector<uint64_t> tgt;
    if (!MH::ParseOrderBlob(blob, tgt)) {
        UE_LOGW("meadow_db: malformed order blob from slot %u -- dropped",
                static_cast<unsigned>(senderSlot));
        return;
    }
    const bool host = IsHost();
    if (!host && senderSlot != 0) {
        UE_LOGW("meadow_db: non-host order line from slot %u dropped (host-canonical lane)",
                static_cast<unsigned>(senderSlot));
        return;
    }
    std::map<uint64_t, int32_t> cur;
    std::vector<uint64_t> seq;
    if (!MH::HashStore(cur, &seq)) return;
    const int32_t n = static_cast<int32_t>(seq.size());
    // In-flight appends the target does not list yet keep their relative order at the tail.
    const std::vector<int32_t> perm = MH::PermutationTo(seq, tgt);
    bool identity = true;
    for (int32_t i = 0; i < n; ++i)
        if (perm[static_cast<size_t>(i)] != i) { identity = false; break; }
    if (!identity) {
        {
            ApplyScope scope;
            if (!MS::ReorderRows(perm.data(), n)) {
                UE_LOGW("meadow_db: order permute failed (n=%d) -- dropped", n);
                return;
            }
            MS::ApplyGenSignalList();
        }
        std::vector<uint64_t> ns;
        ns.reserve(static_cast<size_t>(n));
        for (int32_t i = 0; i < n; ++i)
            ns.push_back(seq[static_cast<size_t>(perm[static_cast<size_t>(i)])]);
        seq.swap(ns);
        ++g_cOrderApplied;
        UE_LOGI("meadow_db: applied order from slot %u (n=%d)",
                static_cast<unsigned>(senderSlot), n);
        NotifyApplied();
    }
    if (host && senderSlot != 0) {
        // The canonical back to everyone, so the author sees its state confirmed. The same FIFO
        // guard as a writer's order: never broadcast an order that references a still-pending
        // append or delete.
        auto* s = g_session.load(std::memory_order_acquire);
        const bool ok = (s && s->connected())
                            ? (g_pending.empty() && SendOrder(s, seq, -1))
                            : true;
        if (ok) {
            g_orderBase = seq;
            g_orderPending = false;
            g_owedAll = false;
            ++g_cCanonicalSent;
        } else {
            g_owedAll = true;  // the retry sends it once no line waits
            g_orderPending = true;
        }
    } else {
        g_orderBase = seq;
        g_orderPending = false;
    }
}

// A delete that found no row waits in the pen for its row's append (the pen says a refusal).
void DeleteOrHold(uint64_t hash, const row_pen::Author& author) {
    if (!ApplyDeleteByHash(hash)) g_pen.HoldDelete(hash, author, Clock::now());
}

// A parked line back to its apply, in the order it came; false while the database is still away.
bool ReplayParked(row_pen::Kind kind, const std::vector<uint8_t>& blob, uint64_t hash,
                  const row_pen::Author& author) {
    if (Away()) return false;
    switch (kind) {
    case row_pen::Kind::Append: ApplyAppendBlob(blob, author.slot); break;
    case row_pen::Kind::Delete: DeleteOrHold(hash, author); break;
    case row_pen::Kind::Order:  ApplyOrderBlob(blob, author.slot); break;
    }
    return true;
}

void LogTotals(Clock::time_point now) {
    if (now < g_nextStats) return;
    g_nextStats = now + std::chrono::seconds(60);
    if (!(g_cAppendsSent || g_cDeletesSent || g_cAppendsApplied || g_cDeletesApplied || g_cTombConsumed ||
          g_cSeedLines || g_cOrderSent || g_cOrderApplied || g_cCanonicalSent || !g_pending.empty()))
        return;
    UE_LOGI("meadow_db: session totals sent=%llu/%llu applied=%llu/%llu "
            "order=%llu/%llu canonical=%llu tombConsumed=%llu seed=%llu pending=%zu tombs=%zu",
            static_cast<unsigned long long>(g_cAppendsSent),
            static_cast<unsigned long long>(g_cDeletesSent),
            static_cast<unsigned long long>(g_cAppendsApplied),
            static_cast<unsigned long long>(g_cDeletesApplied),
            static_cast<unsigned long long>(g_cOrderSent),
            static_cast<unsigned long long>(g_cOrderApplied),
            static_cast<unsigned long long>(g_cCanonicalSent),
            static_cast<unsigned long long>(g_cTombConsumed),
            static_cast<unsigned long long>(g_cSeedLines),
            g_pending.size(), g_pen.HeldDeletes());
}

}  // namespace

// Entry points.

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    meadow_db_writers::Watch(&OnWriterPre, &OnWriterPost);
}

void Tick() {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return;
    const auto now = Clock::now();
    LogTotals(now);
    // Lines that waited for the database go back, in order, once it is here again, a few more each tick.
    // A held delete's append may be among them, or still on its way, so the held deletes keep no clock while
    // anything is parked or the database is away, and get a full hold again when it is back. Away() is read
    // only while one of the two waits.
    if (g_pen.Parked() > 0 || g_pen.HeldDeletes() > 0 || internal::HasOwedSeeds()) {
        const bool away = Away();
        // A seed owed while the database was away runs before the drain, from the database as the pen left it.
        if (!away && internal::HasOwedSeeds()) internal::RunOwedSeeds();
        if (g_pen.Parked() > 0 && !away) {
            g_drained += g_pen.Drain(&ReplayParked, kDrainPerTick);
            if (g_pen.Parked() == 0) {
                g_awaySaid = false;
                UE_LOGI("meadow_db: the database is back -- %zu waiting line(s) applied in their order", g_drained);
                g_drained = 0;
            }
        }
        const bool parking = away || g_pen.Parked() > 0;
        if (g_wasParking && !parking) g_pen.RestampDeletes(now);
        g_wasParking = parking;
    } else {
        g_wasParking = false;
    }
    // The retries -- a line whose send failed or waits for this client's world-ready, a delete that
    // came before its row, an order held behind them, a row's chunks in flight -- once a second, and
    // only while one of them waits.
    if (g_pending.empty() && g_pen.HeldDeletes() == 0 && !g_orderPending && !g_owedAll && g_owedSlots.None() &&
        g_assembler.Idle() && g_orderAsm.Idle())
        return;
    if (now < g_nextRetry) return;
    g_nextRetry = now + kRetryInterval;
    g_assembler.Sweep(now, kAssemblyTTL);
    g_orderAsm.Sweep(now, kAssemblyTTL);
    if (!g_wasParking) g_pen.ExpireDeletes(now);
    if (!EnsurePrimed()) return;
    g_pen.RetryDeletes(&ApplyDeleteByHash);
    RetryPending(s);
    if ((g_orderPending || g_owedAll || g_owedSlots.Any()) && g_pending.empty() && g_pen.Parked() == 0) {
        std::map<uint64_t, int32_t> cur;
        std::vector<uint64_t> seq;
        if (MH::HashStore(cur, &seq)) {
            SendOrderIfDiffers(s, seq);
            SendOwedOrders(s, seq);
        }
    }
}

void OnAppendChunk(const coop::net::BlobChunkPayload& p, uint8_t senderSlot) {
    if (senderSlot >= coop::net::kMaxPeers) return;
    std::vector<uint8_t> blob;
    if (!g_assembler.OnChunk(p, senderSlot, blob)) return;
    if (Parking()) {
        const uint64_t hash = coop::signal_wire::ContentHash(blob);
        ParkLine(row_pen::Kind::Append, std::move(blob), hash, coop::players::RowAuthorOf(senderSlot));
    } else {
        ApplyAppendBlob(blob, senderSlot);
    }
}

void OnDelete(const coop::net::ContentHashPayload& p, uint8_t senderSlot) {
    if (senderSlot >= coop::net::kMaxPeers) return;
    if (p.contentHash == 0) return;
    const row_pen::Author author = coop::players::RowAuthorOf(senderSlot);
    if (Parking()) ParkLine(row_pen::Kind::Delete, {}, p.contentHash, author);
    else DeleteOrHold(p.contentHash, author);
}

void OnOrderChunk(const coop::net::BlobChunkPayload& p, uint8_t senderSlot) {
    if (senderSlot >= coop::net::kMaxPeers) return;
    std::vector<uint8_t> blob;
    if (!g_orderAsm.OnChunk(p, senderSlot, blob)) return;
    // A client's line waits only when it can apply: the host's (a client drops any other).
    if ((IsHost() || senderSlot == 0) && Parking())
        ParkLine(row_pen::Kind::Order, std::move(blob), 0, coop::players::RowAuthorOf(senderSlot));
    else
        ApplyOrderBlob(blob, senderSlot);
}

SentCounts SentLines() {
    return {g_cAppendsSent, g_cDeletesSent, g_cOrderSent, g_cCanonicalSent};
}

void DebugHoldAppends(bool hold) {
    g_debugHoldAppends = hold;
}

void DebugAway(bool away) {
    g_debugAway = away;
}

bool ParkedRow(uint64_t hash) {
    return g_pen.ParkedAppend(hash);
}

bool OwesCanonical() {
    return g_owedAll;
}

void SetApplyObserver(ApplyObserver fn) {
    g_applyObserver = fn;
}

void OnDisconnect(coop::subsystems::DisconnectEdge edge) {
    g_assembler.Clear();
    g_orderAsm.Clear();
    g_shadow.clear();
    g_pending.clear();
    g_orderBase.clear();
    g_orderPending = false;
    g_owedAll = false;
    g_owedSlots.ClearAll();
    g_debugHoldAppends = false;
    g_debugAway = false;
    // A host whose last guest left keeps the pen: its lines apply once the shadow is taken again.
    if (edge == coop::subsystems::DisconnectEdge::SessionEnd) {
        g_pen.Clear();
        g_awaySaid = false;
        g_wasParking = false;
        g_drained = 0;
    }
    internal::ResetJoinSeeds();
    g_primed = false;
    g_primeMissed = false;
    g_primeCount = 0;
    g_primedIn.Reset();
    g_nextSeq = 1;
    g_nextRetry = {};
    g_opCounter = 0;
    g_cAppendsSent = g_cDeletesSent = g_cAppendsApplied = g_cDeletesApplied = 0;
    g_cTombConsumed = g_cSeedLines = 0;
    g_cOrderSent = g_cOrderApplied = g_cCanonicalSent = 0;
}

namespace internal {

std::vector<Pending>& Waiting() { return g_pending; }
uint64_t OpCounter() { return g_opCounter; }
coop::row_pen::RowPen& Pen() { return g_pen; }
coop::net::Session* SessionPtr() { return g_session.load(std::memory_order_acquire); }

bool IsHost() {
    auto* s = g_session.load(std::memory_order_acquire);
    return s && s->role() == coop::net::Role::Host;
}

uint32_t NextSeq() { return g_nextSeq++; }

bool SendOrder(coop::net::Session* s, const std::vector<uint64_t>& seq, int toSlot) {
    const std::vector<uint8_t> blob = MH::OrderBlob(seq);
    if (toSlot < 0)
        return coop::blob_chunks::SendBlob(
            s, coop::net::ReliableKind::MeadowOrder, g_nextSeq++, blob);
    return coop::blob_chunks::SendBlobToSlot(
        s, toSlot, coop::net::ReliableKind::MeadowOrder, g_nextSeq++, blob);
}

void OweOrderTo(int slot) { g_owedSlots.Set(slot); }

bool DatabaseAway() { return Away(); }
void CountSeedLines(uint64_t n) { g_cSeedLines += n; }

void ForgetSlot(uint8_t slot) {
    g_assembler.ClearSlot(slot);
    g_orderAsm.ClearSlot(slot);
    g_owedSlots.Clear(slot);
}

}  // namespace internal

}  // namespace coop::meadow_db_sync

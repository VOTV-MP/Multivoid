// coop/interactables/signal_sync.cpp -- see coop/interactables/signal_sync.h.

#include "coop/interactables/signal_sync.h"

#include "coop/config/config.h"  // ReadEnv (drill mutate knob)
#include "coop/dev/row_pen_hold.h"  // [dev] a drill's hold on the incoming rows
#include "coop/net/blob_chunks.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/interactables/signal_wire.h"
#include "coop/player/row_author.h"
#include "coop/row_pen/row_pen.h"
#include "coop/session/join_seed.h"
#include "coop/session/net_pump.h"
#include "coop/session/world_load_episode.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/desk/saved_signals.h"
#include "ue_wrap/desk/signal_dynamic.h"
#include "ue_wrap/world/world_singleton.h"

#include <atomic>
#include <chrono>
#include <map>
#include <vector>

namespace coop::signal_sync {
namespace {

namespace UE = ue_wrap::saved_signals;
namespace SD = ue_wrap::signal_dynamic;
namespace RP = coop::row_pen;
using Clock = std::chrono::steady_clock;

std::atomic<coop::net::Session*> g_session{nullptr};

constexpr auto kPollInterval = std::chrono::milliseconds(1000);
constexpr auto kAssemblyTTL  = std::chrono::seconds(20);
constexpr size_t kDrainPerTick = 16;  // parked lines replayed at a stretch's first tick, 16 more at each next

struct ShadowRow {
    UE::RowKey key;
    uint64_t   hash = 0;  // signal_wire::ContentHash (0 = hash-unknown)
    bool       sent = true;
};
std::vector<ShadowRow> g_shadow;
bool g_primed = false;
ue_wrap::CachedObjRef g_primedIn;  // the gamemode whose list the shadow was read from
uint32_t g_nextSeq = 1;
Clock::time_point g_nextPoll{};
uint64_t g_appendsSent = 0;   // rows the poll broadcast as new, over all sessions
uint64_t g_pollsSent = 0;     // polls that left no row of the list unsent, over the process
size_t g_linesForwarded = 0;  // the pen's lines sent to joiners, over the process
int32_t g_rowsMetInFlush = 0;      // what the last flush found new on the list
int32_t g_removalsMetInFlush = 0;  // and gone from it

bool ReadsAway() { return coop::dev::row_pen_hold::Away(coop::dev::row_pen_hold::Lane::Signals); }

// The list's row count, or -1 while it cannot be read: what the poll and a joiner's seed go by.
int32_t Listed() { return ReadsAway() ? -1 : UE::Count(); }
bool SeedOwed();

// Whether the shadow is this world's: read, and from the gamemode that is here now.
bool Primed() { return g_primed && g_primedIn.Alive(); }

// An incoming row waits while the list is away or not read yet, while a joiner is owed its seed (the session
// has relayed the row to that joiner, and a seed that read it in the list would send it again), or while a
// drill holds the lane.
bool Unsettled() {
    return !Primed() || Listed() < 0 || SeedOwed() ||
           coop::dev::row_pen_hold::Holds(coop::dev::row_pen_hold::Lane::Signals);
}

coop::blob_chunks::Assembler g_assembler;

struct AppliedMark {
    UE::RowKey key;
    uint64_t hash;
    Clock::time_point at;
};
std::vector<AppliedMark> g_applied;

void (*g_rowApplied)() = nullptr;   // SetRowAppliedListener

// The lane's pen (coop/row_pen): the rows and deletes that arrive while the lane cannot ask the game at all --
// unsettled (a join load, a world travel, the array still filling) or with no gamemode -- or behind others
// that already wait, in the order they came. "Not yet" is the lane's state and never a row's, so a row is
// tried once the lane settles and then leaves, applied or refused; nothing is retried. No wall-clock TTL: a
// timer here would be a drop one level up. MTA keeps no such pen: a packet it cannot apply yet is a protocol
// error (reference/mtasa-blue/Client/mods/deathmatch/logic/CPacketHandler.cpp:760-765); ours exists because
// our world loads after the link is up and travels mid-session.
const char* WhyWaits() {
    if (!UE::EnsureResolved()) return "the class is not resolved";
    if (coop::world_load_episode::InEpisode()) return "the join's world is loading";
    if (Listed() < 0) return "there is no list to read";
    if (!g_primed) return "the list has not been read yet";
    if (SeedOwed()) return "a joiner waits for the list first";
    if (coop::dev::row_pen_hold::Holds(coop::dev::row_pen_hold::Lane::Signals)) return "a drill holds the lane";
    return "the game answers not now";
}
RP::RowPen g_pen{"signal_sync", &WhyWaits};
bool Parking() { return Unsettled() || g_pen.Parked() > 0; }
bool g_refusedSaid = false;  // a relayed row refused at the pen's bound was said; unsaid once the pen empties

coop::net::RefusalTally g_refusals{"signal_sync"};

bool IsHostRole() {
    auto* s = g_session.load(std::memory_order_acquire);
    return s && s->role() == coop::net::Role::Host;
}

void NoteRefusal(uint8_t slot, const char* why) {
    g_refusals.Note(slot, why, Clock::now());
}
// The client lane is mute until its own world-ready announce: a pre-ready client line reaching
// the host before the flip rides the seed back as a duplicate. The host is always ready.
bool CanSend() {
    return IsHostRole() || coop::net_pump::HasAnnouncedWorldReady();
}

uint64_t HashRow(const SD::Row& r) {
    const std::vector<uint8_t> blob = coop::signal_wire::Serialize(r);
    return coop::signal_wire::ContentHash(blob);
}

bool SendRowBlob(coop::net::Session* s, const SD::Row& r) {
    const std::vector<uint8_t> blob = coop::signal_wire::Serialize(r);
    const uint32_t seq = g_nextSeq++;
    if (!coop::blob_chunks::SendBlob(s, coop::net::ReliableKind::SavedSignalAppend, seq, blob))
        return false;
    UE_LOGI("signal_sync: row broadcast (seq=%u, '%ls' lvl %d)",
            seq, r.name.c_str(), r.level);
    return true;
}

// Delete the local row whose shadow hash matches (alignment-verified; defers
// on mismatch -- the email_sync ApplyDeleteByHash doctrine).
bool ApplyDeleteByHash(uint64_t hash) {
    if (!g_primed) return false;
    if (hash == 0) return false;  // 0 marks hash-unknown shadow rows
    for (size_t i = 0; i < g_shadow.size(); ++i) {
        if (g_shadow[i].hash != hash) continue;
        UE::RowKey live;
        if (!UE::ReadRowKey(static_cast<int32_t>(i), live) || !(live == g_shadow[i].key))
            return false;
        if (!UE::DeleteSignal(static_cast<int32_t>(i))) return false;
        g_shadow.erase(g_shadow.begin() + static_cast<ptrdiff_t>(i));
        UE_LOGI("signal_sync: applied remote delete (row %zu, hash %016llx)",
                i, static_cast<unsigned long long>(hash));
        return true;
    }
    return false;
}

// The first field, in the wire's order, where two copies of a row differ; null when they agree. The photo is left
// out, as the identity leaves it out.
const char* FirstDifference(const SD::Row& a, const SD::Row& b) {
    if (a.frequency != b.frequency) return "frequency";
    if (a.quality != b.quality) return "quality";
    if (a.objectType != b.objectType) return "objectType";
    if (a.isCopy != b.isCopy) return "isCopy";
    if (a.level != b.level) return "level";
    if (a.polarity != b.polarity) return "polarity";
    if (a.size != b.size) return "size";
    if (a.decoded != b.decoded) return "decoded";
    if (a.downloadedAtQuality != b.downloadedAtQuality) return "downloadedAtQuality";
    if (a.locX != b.locX || a.locY != b.locY) return "location";
    if (a.date != b.date) return "date";
    if (a.name != b.name) return "name";
    if (a.id != b.id) return "id";
    if (a.object != b.object) return "object";
    if (a.signal != b.signal) return "signal";
    return nullptr;
}

// The row the game stored is read back against the one that was sent. A row that hashes differently here than where
// it was sent cannot be named by its identity on this machine, and the shadow, which keeps the sent hash, would not
// show it; one that differs only in the case its names render in is said as well, the identity folding that. Said
// for the first few only.
void CheckStored(int32_t index, uint64_t sentHash, const SD::Row& sent) {
    static int said = 0;
    constexpr int kSayMax = 3;
    SD::Row stored;
    if (said >= kSayMax || !UE::ReadRow(index, stored)) return;
    const uint64_t storedHash = HashRow(stored);
    const char* field = FirstDifference(sent, stored);
    if (storedHash == sentHash && !field) return;
    ++said;
    UE_LOGW("signal_sync: the game stored row '%ls' as %016llx, the sent %016llx -- first difference: %s%s (%d of %d)",
            sent.name.c_str(), static_cast<unsigned long long>(storedHash), static_cast<unsigned long long>(sentHash),
            field ? field : "none", storedHash == sentHash ? " (case only; same identity)" : "", said, kSayMax);
}

// The apply core. Terminal: the row is correctly dead (a held delete won), unreadable, or refused by
// the game -- each final, since the same row would meet the same answer again. NotNow: the game
// cannot be asked yet, which the caller parks.
enum class ApplyVerdict { Applied, Terminal, NotNow };

ApplyVerdict ApplyRowBlob(const std::vector<uint8_t>& blob, uint8_t senderSlot) {
    const uint64_t hash = coop::signal_wire::ContentHash(blob);
    if (g_pen.ConsumeDelete(hash)) {
        UE_LOGI("signal_sync: append from slot %u dropped -- a held delete won the race",
                static_cast<unsigned>(senderSlot));
        return ApplyVerdict::Terminal;
    }
    SD::Row row;
    if (!coop::signal_wire::Deserialize(blob, row)) {
        NoteRefusal(senderSlot, "the row blob is malformed");
        return ApplyVerdict::Terminal;
    }
    if (!UE::EnsureResolved()) return ApplyVerdict::NotNow;
    const ue_wrap::RowApply r = UE::ApplySaveSignal(row);
    if (r.result == ue_wrap::RowApplyResult::NotNow) return ApplyVerdict::NotNow;
    if (r.result == ue_wrap::RowApplyResult::Refused) {
        if (coop::dev::row_pen_hold::NotNowRed()) return ApplyVerdict::NotNow;   // [dev] the red
        NoteRefusal(senderSlot, r.why);
        return ApplyVerdict::Terminal;
    }
    const int32_t n = UE::Count();
    UE::RowKey key;
    if (n > 0 && UE::ReadRowKey(n - 1, key)) {
        g_applied.push_back({key, hash, Clock::now()});
        CheckStored(n - 1, hash, row);
    }
    UE_LOGI("signal_sync: applied row from slot %u ('%ls' lvl %d)",
            static_cast<unsigned>(senderSlot), row.name.c_str(), row.level);
    if (g_rowApplied) g_rowApplied();
    return ApplyVerdict::Applied;
}

// A row into the pen. A client's row the pen refuses was already relayed to the other peers, so a host has
// them delete it: then every list agrees with its own. A refused delete is only said, by the pen.
void ParkRow(std::vector<uint8_t>&& blob, const RP::Author& author) {
    const uint64_t hash = coop::signal_wire::ContentHash(blob);
    if (g_pen.Park(RP::Kind::Append, std::move(blob), hash, author)) return;
    if (g_pen.ConsumeDelete(hash)) return;  // its delete came first and went to every peer with it: they are even
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !author.client || !IsHostRole()) return;
    coop::net::ContentHashPayload p{hash};
    s->SendReliableWhereRelayed(coop::net::ReliableKind::SavedSignalDelete, &p, sizeof(p));
    if (g_refusedSaid) return;
    g_refusedSaid = true;
    UE_LOGI("signal_sync: a row from slot %u was refused after its relay -- the peers are told to delete it",
            static_cast<unsigned>(author.slot));
}

void CompleteAssembly(std::vector<uint8_t>&& blob, uint8_t senderSlot) {
    // While rows wait, a newly completed blob goes behind them, never ahead, and an unsettled lane takes none,
    // so the pen is the one ordering point for the whole unsettled window.
    if (Parking() || ApplyRowBlob(blob, senderSlot) == ApplyVerdict::NotNow)
        ParkRow(std::move(blob), coop::players::RowAuthorOf(senderSlot));
}

// A delete that finds no row waits in the pen for its row's append (the pen says a refusal).
void DeleteOrHold(uint64_t hash, const RP::Author& author) {
    if (!ApplyDeleteByHash(hash)) g_pen.HoldDelete(hash, author, Clock::now());
}

// A parked line back to its apply, in the order it came; false while the game cannot be asked.
bool Replay(RP::Kind kind, const std::vector<uint8_t>& blob, uint64_t hash, const RP::Author& author) {
    if (kind == RP::Kind::Delete) {
        DeleteOrHold(hash, author);
        return true;
    }
    return ApplyRowBlob(blob, author.slot) != ApplyVerdict::NotNow;
}

// --- the ready-edge join seed (shared helper + this lane's adapter) ---

// A seed reads the list once it can be read and the lane has read it.
bool SeedHere() { return UE::EnsureResolved() && Listed() >= 0 && Primed(); }

// The rows the shadow holds that no peer has been told of: the next poll broadcasts them.
void SeedUntold(std::map<uint64_t, int32_t>& out) {
    for (const ShadowRow& srow : g_shadow)
        if (!srow.sent && srow.hash != 0) ++out[srow.hash];
}

bool SeedHashArray(std::map<uint64_t, int32_t>& out) {
    if (!UE::EnsureResolved() || ReadsAway()) return false;
    const int32_t n = UE::Count();
    if (n < 0) return false;
    for (int32_t i = 0; i < n; ++i) {
        SD::Row r;
        if (!UE::ReadRow(i, r)) return false;  // unreadable => fail the WHOLE capture
        ++out[HashRow(r)];
    }
    return true;
}

int SeedSendAppendToSlot(coop::net::Session* s, int peerSlot, uint64_t hash, int32_t count) {
    if (!UE::EnsureResolved()) return 0;
    const int32_t n = UE::Count();
    for (int32_t i = 0; i < n; ++i) {
        SD::Row r;
        if (!UE::ReadRow(i, r)) continue;
        if (HashRow(r) != hash) continue;
        if (!UE::ReadRow(i, r, /*withImage=*/true)) continue;  // the photo for the row that is sent, not each scanned
        const std::vector<uint8_t> blob = coop::signal_wire::Serialize(r);
        int sent = 0;
        for (int32_t k = 0; k < count; ++k) {
            if (coop::blob_chunks::SendBlobToSlot(
                    s, peerSlot, coop::net::ReliableKind::SavedSignalAppend, g_nextSeq++, blob))
                ++sent;
        }
        return sent;
    }
    return 0;  // raced away since capture -- fine
}

int SeedSendDeleteToSlot(coop::net::Session* s, int peerSlot, uint64_t hash, int32_t count) {
    int sent = 0;
    for (int32_t k = 0; k < count; ++k) {
        coop::net::ContentHashPayload p{hash};
        if (s->SendReliableToSlot(peerSlot, coop::net::ReliableKind::SavedSignalDelete,
                                  &p, sizeof(p)))
            ++sent;
    }
    return sent;
}

RP::RowPen& SeedPen() { return g_pen; }

int SeedForwardLine(coop::net::Session* s, int peerSlot, RP::Kind kind, const std::vector<uint8_t>& blob,
                    uint64_t hash, const RP::Author& /*author*/) {
    if (coop::dev::row_pen_hold::ForwardOffRed()) return 0;   // [dev] the red: the joiner gets none of the pen's lines
    bool sent = false;
    if (kind == RP::Kind::Append) {
        sent = coop::blob_chunks::SendBlobToSlot(s, peerSlot, coop::net::ReliableKind::SavedSignalAppend,
                                                 g_nextSeq++, blob);
    } else if (kind == RP::Kind::Delete) {
        coop::net::ContentHashPayload p{hash};
        sent = s->SendReliableToSlot(peerSlot, coop::net::ReliableKind::SavedSignalDelete, &p, sizeof(p));
    }
    if (!sent) return 0;
    ++g_linesForwarded;
    return 1;
}

constexpr coop::join_seed::LaneAdapter kSeedAdapter{
    "signal_sync", &SeedHashArray, nullptr, &SeedUntold, &SeedSendAppendToSlot,
    &SeedSendDeleteToSlot, &SeedPen, &SeedForwardLine, nullptr, nullptr};
coop::join_seed::Seeder g_seeder{kSeedAdapter};
bool SeedOwed() { return g_seeder.HasOwed(); }

}  // namespace

void CaptureJoinSnapshot(int peerSlot) {
    if (!IsHostRole()) return;
    // Drill mutate control: with the capture disabled the in-window drill email must NOT arrive
    // (RED), which proves the seed, and not a leftover retry, is the delivery mechanism.
    // Env-gated, drill-only.
    if (coop::config::ReadEnv("VOTVCOOP_SEED_DISABLE") == "1") {
        UE_LOGW("%s: capture DISABLED by drill knob VOTVCOOP_SEED_DISABLE", "signal_sync");
        return;
    }
    g_seeder.Capture(peerSlot);
}

void CancelJoinSnapshot(int peerSlot) { g_seeder.Cancel(peerSlot); }

bool JoinSnapshotCaptured(int peerSlot) { return g_seeder.Captured(peerSlot); }

bool Settled() { return g_primed; }

size_t WaitingRows() { return g_pen.Parked(); }

size_t HeldDeletes() { return g_pen.HeldDeletes(); }

uint64_t RowsEverWaited() { return g_pen.EverParked(); }

uint64_t AppendsSent() { return g_appendsSent; }

uint64_t PollsSent() { return g_pollsSent; }

size_t LinesForwarded() { return g_linesForwarded; }

bool SeedOwedToAny() { return g_seeder.HasOwed(); }

int32_t RowsMetInFlush() { return g_rowsMetInFlush; }

int32_t RemovalsMetInFlush() { return g_removalsMetInFlush; }

void SetRowAppliedListener(void (*fn)()) { g_rowApplied = fn; }

uint64_t RowIdentity(int32_t index) {
    UE::RowKey key;
    if (index < 0 || !UE::ReadRowKey(index, key)) return 0;
    // A row applied since the last poll is not in the shadow yet.
    for (const AppliedMark& a : g_applied)
        if (a.key == key) return a.hash;
    const size_t i = static_cast<size_t>(index);
    if (g_primed && i < g_shadow.size() && g_shadow[i].key == key && g_shadow[i].hash != 0) return g_shadow[i].hash;
    SD::Row row;   // authored here since the poll, or the list moved under the shadow
    return UE::ReadRow(index, row) ? HashRow(row) : 0;
}

void QueueConnectBroadcastForSlot(int peerSlot) {
    if (!IsHostRole()) return;
    g_seeder.SeedForSlot(g_session.load(std::memory_order_acquire), peerSlot, SeedHere());
}

void OnDisconnectSlot(int peerSlot) {
    // Slot teardown is a row transition (roster doctrine): the leaver's half
    // assemblies and seed bracket must not survive into a recycled occupant.
    if (peerSlot >= 0 && peerSlot < 256) {
        g_assembler.ClearSlot(static_cast<uint8_t>(peerSlot));
    }
    g_seeder.Cancel(peerSlot);
}

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
}

namespace {

void Unprime() {
    if (!g_primed) return;
    g_primed = false;
    g_primedIn.Reset();
    g_shadow.clear();
    g_applied.clear();
}

void LeaveWorld() {
    if (!g_primed) return;
    Unprime();
    if (g_pen.Parked() == 0) g_pen.Clear();  // the held deletes of the world that went
}

// The list lives in the gamemode, and the lane does not run between two worlds: a shadow read from a gamemode
// that is gone is no shadow of this one's list, and a diff against it would tell every peer to drop each row.
void LeaveGoneWorld() {
    if (!Primed()) LeaveWorld();
}

// One pass over the list: the shadow meets it, what is new or gone goes to the peers ready now, a held delete
// that finds its row applies, and an owed seed runs. The 1 Hz poll, and the flush before a slot is ready.
void Poll(coop::net::Session* s, Clock::time_point now) {
    // JOIN-EPISODE BOUNDARY. While THIS client is inside its own join world-load, savedSignals is
    // being torn down and re-materialized by the LOAD, not by any player verb -- so the shadow must
    // never prime against that window nor diff across it, or the mid-load positional diff
    // broadcasts a FALSE SavedSignalDelete for save rows the load then replaces, and the host
    // deletes its content-identical real rows. A host delete arriving mid-load waits in the pen and
    // lands after the post-load re-prime. The host never arms the episode.
    if (coop::world_load_episode::InEpisode()) {
        Unprime();
        return;
    }

    g_assembler.Sweep(now, kAssemblyTTL);
    for (auto it = g_applied.begin(); it != g_applied.end();) {
        if (now - it->at > kAssemblyTTL) it = g_applied.erase(it);
        else ++it;
    }

    const int32_t n = Listed();
    if (n < 0) {
        // World down: fresh allocations at world-up -- never diff across it.
        LeaveWorld();
        return;
    }

    if (!g_primed) {
        g_shadow.clear();
        g_shadow.reserve(static_cast<size_t>(n));
        for (int32_t i = 0; i < n; ++i) {
            ShadowRow srow;
            UE::ReadRowKey(i, srow.key);
            SD::Row r;
            if (UE::ReadRow(i, r)) srow.hash = HashRow(r);
            g_shadow.push_back(srow);
        }
        g_primed = true;
        g_primedIn.Set(ue_wrap::world_singleton::Gamemode());
        UE_LOGI("signal_sync: shadow primed at %d saved signal(s)", n);
    } else {
        std::vector<UE::RowKey> cur(static_cast<size_t>(n));
        bool readable = true;
        for (int32_t i = 0; i < n; ++i) {
            if (!UE::ReadRowKey(i, cur[static_cast<size_t>(i)])) {
                readable = false;
                break;
            }
        }
        if (!readable) return;

        std::vector<ShadowRow> next;
        next.reserve(static_cast<size_t>(n));
        std::vector<uint64_t> removed;
        size_t j = 0;
        for (const ShadowRow& srow : g_shadow) {
            if (j < cur.size() && srow.key == cur[j]) {
                next.push_back(srow);
                ++j;
            } else if (srow.hash != 0) {
                // hash 0 = was unreadable at shadow time; never broadcast the hash-unknown sentinel
                // as a delete key.
                removed.push_back(srow.hash);
            }
        }
        for (; j < cur.size(); ++j) {
            ShadowRow srow;
            srow.key = cur[j];
            bool wireApplied = false;
            for (auto it = g_applied.begin(); it != g_applied.end(); ++it) {
                if (it->key == cur[j]) {
                    srow.hash = it->hash;
                    srow.sent = true;
                    g_applied.erase(it);
                    wireApplied = true;
                    break;
                }
            }
            if (!wireApplied) {
                SD::Row r;
                if (UE::ReadRow(static_cast<int32_t>(j), r)) {
                    srow.hash = HashRow(r);
                    srow.sent = false;
                } else {
                    UE_LOGW("signal_sync: unreadable new row %zu -- skipped", j);
                }
            }
            next.push_back(srow);
        }
        g_shadow = std::move(next);

        if (!removed.empty() && s->connected() && CanSend()) {
            for (uint64_t h : removed) {
                coop::net::ContentHashPayload p{h};
                s->SendReliable(coop::net::ReliableKind::SavedSignalDelete, &p, sizeof(p));
                UE_LOGI("signal_sync: delete broadcast (hash %016llx)",
                        static_cast<unsigned long long>(h));
            }
        }
    }

    g_pen.RetryDeletes(&ApplyDeleteByHash);
    // A seed that waited for the list runs now that the shadow has met it, before anything is broadcast.
    if (g_seeder.HasOwed()) g_seeder.RunOwed(s);

    if (s->connected() && CanSend()) {
        bool refused = false;
        for (size_t i = 0; i < g_shadow.size(); ++i) {
            ShadowRow& srow = g_shadow[i];
            if (srow.sent) continue;
            // No world-ready receiver: on the host every absent peer gets this row through the
            // save and the seed (SeedSendAppendToSlot), so the row counts as sent; retrying it
            // across a future ready edge was the measured duplicate, a row broadcast to a joiner
            // whose save already holds it. The flush before a slot is ready runs while the joiner
            // is not one of the ready, so what it sends never reaches that joiner twice. On a
            // client no ready receiver means the host is gone, and the row has nowhere to go.
            // Asked before the send, so a broadcast nobody could receive is not sent; a peer lost
            // between this check and the send is still refused once (a net-thread disconnect), and
            // the next poll counts the row as sent.
            if (!s->AnyWorldReadyPeer()) { srow.sent = true; continue; }
            SD::Row r;
            if (!UE::ReadRow(static_cast<int32_t>(i), r, /*withImage=*/true)) {
                srow.sent = true;
                continue;
            }
            if (!SendRowBlob(s, r)) {   // refused with a live audience: retry next poll
                refused = true;
                break;
            }
            ++g_appendsSent;
            srow.sent = true;
        }
        if (!refused) ++g_pollsSent;
    }
}

// [dev] What a flush finds the shadow has not met, new rows and gone ones, by the poll's own walk: the seed
// drill's measure of what it put there.
void CountUnmet() {
    const int32_t n = Listed();
    int32_t met = 0;
    for (const ShadowRow& srow : g_shadow) {
        UE::RowKey key;
        if (met < n && UE::ReadRowKey(met, key) && key == srow.key) ++met;
    }
    g_rowsMetInFlush = n - met;
    g_removalsMetInFlush = static_cast<int32_t>(g_shadow.size()) - met;
}

}  // namespace

void Tick() {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return;
    if (!UE::EnsureResolved()) return;
    LeaveGoneWorld();
    // The pen drains FIRST, every tick and not at 1 Hz: its lines are already-delivered state waiting only on
    // the lane, whose own settle predicate is the anchor, not a bare engine resolve -- after a mid-session
    // travel the array resolves while still filling. A held delete's append may be among the lines, so the
    // held deletes keep no clock while any waits or the lane can take none, and get a full hold again after.
    if (!Unsettled()) g_pen.Drain(&Replay, kDrainPerTick);
    if (g_pen.Parked() == 0) g_refusedSaid = false;
    const auto now = Clock::now();
    g_pen.TickDeletes(Parking(), now);
    g_refusals.Flush(now);  // a burst's summed line once its window has passed
    if (now < g_nextPoll) return;
    g_nextPoll = now + kPollInterval;
    Poll(s, now);
}

int32_t Flush() {
    auto* s = g_session.load(std::memory_order_acquire);
    g_rowsMetInFlush = g_removalsMetInFlush = 0;
    LeaveGoneWorld();
    if (!s || !s->running() || !SeedHere()) return -1;
    CountUnmet();
    if (!coop::dev::row_pen_hold::FlushOffRed()) Poll(s, Clock::now());
    return Listed();
}

void OnAppendChunk(const coop::net::BlobChunkPayload& p, uint8_t senderSlot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s) return;
    if (senderSlot >= coop::net::kMaxPeers) return;
    std::vector<uint8_t> blob;
    if (g_assembler.OnChunk(p, senderSlot, blob))
        CompleteAssembly(std::move(blob), senderSlot);
}

void OnDelete(const coop::net::ContentHashPayload& p, uint8_t senderSlot) {
    if (senderSlot >= coop::net::kMaxPeers) return;
    if (p.contentHash == 0) return;  // 0 marks hash-unknown shadow rows, never a row's key
    const RP::Author author = coop::players::RowAuthorOf(senderSlot);
    if (Parking()) g_pen.Park(RP::Kind::Delete, {}, p.contentHash, author);
    else DeleteOrHold(p.contentHash, author);
}

void OnDisconnect(coop::subsystems::DisconnectEdge edge) {
    g_assembler.Clear();
    g_applied.clear();
    g_shadow.clear();
    g_primed = false;
    g_primedIn.Reset();
    g_nextSeq = 1;
    g_nextPoll = {};
    // A host whose last guest left keeps the pen: its lines apply once the lane has primed again. A session's
    // end clears it, so an aborted joiner's rows never drain into a new session's world.
    if (edge == coop::subsystems::DisconnectEdge::SessionEnd || coop::dev::row_pen_hold::EdgeOffRed()) {
        g_pen.Clear();
        g_refusedSaid = false;
    }
    g_refusals.Clear();
    g_seeder.Reset();
}

}  // namespace coop::signal_sync

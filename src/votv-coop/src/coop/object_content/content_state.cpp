// coop/object_content/content_state.cpp -- the lane's tables (see content_detail.h): the revisions the HOST numbers, the
// join snapshots of them, the host's cached capture of each object and the pacing of its fan-out, and a client's
// announced and applied revisions with the gate they make. Game thread.

#include "coop/object_content/content_detail.h"

#include "coop/object_content/content_dev.h"
#include "coop/player/slot_count.h"  // kMaxPeers
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <unordered_map>

namespace coop::object_content::detail::state {
namespace {

// The least gap between two captures of one object, and between two fan-outs of it: the host re-captures and fans out a
// given object at most once in this time (trailing, the newest wins).
constexpr uint64_t kBoardIntervalMs = 2000;

// The gate's liveness bound (see GateBlocked): the largest board picture on the wire, and the quarter of the egress floor
// one board's fan-out is paced at.
constexpr uint64_t kLargestPictureBytes = 522284;    // (486 * 4 + 1) * 268 + 1 KiB: the whiteboard's
constexpr uint64_t kQuarterFloorBps = 262144 / 4;    // a quarter of the lane's 256 KiB/s egress floor

struct Board {
    // HOST: the revision counter, and its picture as last captured.
    uint32_t    rev = 0;
    B::BytesPtr cache;
    uint32_t    cacheRev = 0;
    bool        cached = false;
    uint64_t    lastCaptureMs = 0;  // 0: never
    size_t      streamBytes = 0;    // a streamed kind's last capture
    uint64_t    lastFanoutMs = 0;
    bool        dirty = false;      // a fan-out is owed
    int         author = -1;        // the slot left out of it
    // CLIENT: the newest revision the host announced, and the newest this peer applied.
    bool        hasAnnounced = false;
    uint32_t    announced = 0;
    uint32_t    applied = 0;
    uint64_t    announcedAtMs = 0;
    bool        boundSaid = false;
};

using Boards = std::unordered_map<BoardKey, Board, BoardKeyHash>;
using Snapshot = std::unordered_map<BoardKey, uint32_t, BoardKeyHash>;

Boards   g_boards;
Snapshot g_disk;                              // the revisions at the host's last disk save
Snapshot g_snap[coop::players::kMaxPeers];        // per joiner: at the cut of its world
bool     g_snapSet[coop::players::kMaxPeers] = {};

// A row that holds nothing but what the host announced: no revision of this peer's own, no capture, no fan-out owed.
bool AnnounceOnly(const Board& x) { return x.hasAnnounced && x.rev == 0 && !x.cached && !x.dirty; }

// Before a new row is made for an announce: past kAnnounceRowsMax such rows, the oldest announce's row goes (a host that
// names key after key cannot grow the table; an announce may come before its object's birth, so no object is required).
void DropOldestAnnounceOnly() {
    size_t n = 0;
    Boards::iterator oldest = g_boards.end();
    for (Boards::iterator it = g_boards.begin(); it != g_boards.end(); ++it) {
        if (!AnnounceOnly(it->second)) continue;
        ++n;
        if (oldest == g_boards.end() || it->second.announcedAtMs < oldest->second.announcedAtMs) oldest = it;
    }
    if (n >= kAnnounceRowsMax) g_boards.erase(oldest);
}

Snapshot Revisions() {
    Snapshot s;
    for (const auto& kv : g_boards)
        if (kv.second.rev != 0) s[kv.first] = kv.second.rev;
    return s;
}

// A kind that numbers its own stream (Adapter::streamRev): its picture is read fresh at every send and carries the stream's position,
// read right after the capture on the same step. Nothing is cached and the board's own revision never moves, so a joiner is never owed
// it by a revision: the kind queues it itself.
Got CaptureStreamed(const Adapter& a, BoardKey b, uint64_t nowMs, Picture& out) {
    const auto it = g_boards.find(b);
    if (it != g_boards.end() && it->second.lastCaptureMs != 0 && nowMs - it->second.lastCaptureMs < kBoardIntervalMs) return Got::Soon;
    void* const obj = a.resolve(b.key);
    if (!obj) return Got::Soon;   // not scanned yet: the entry waits for it
    if (a.captureBusy && a.captureBusy(obj)) return Got::Soon;
    B::Bytes bytes;
    if (!a.capture || !a.capture(obj, bytes) || bytes.empty()) {
        g_boards[b].lastCaptureMs = nowMs;   // a failed capture costs what a good one does: not tried again before the interval
        return Got::Soon;
    }
    const uint32_t rev = a.streamRev(b.key);
    Board& x = g_boards[b];
    x.lastCaptureMs = nowMs;
    x.streamBytes = bytes.size();
    out.bytes = std::make_shared<const B::Bytes>(std::move(bytes));
    out.rev = rev;
    return Got::Ok;
}

}  // namespace

uint32_t Revision(BoardKey b) {
    const auto it = g_boards.find(b);
    return it == g_boards.end() ? 0 : it->second.rev;
}

uint32_t Bump(BoardKey b) {
    Board& x = g_boards[b];
    if (++x.rev == 0) x.rev = 1;  // 0 is "never changed"
    x.cached = false;
    return x.rev;
}

void SnapshotFor(int slot) {
    if (slot < 0 || slot >= coop::players::kMaxPeers) return;
    g_snap[slot] = Revisions();
    g_snapSet[slot] = true;
}

void SnapshotFromDisk(int slot) {
    if (slot < 0 || slot >= coop::players::kMaxPeers) return;
    g_snap[slot] = g_disk;
    g_snapSet[slot] = true;
}

void RecordDiskSnapshot() { g_disk = Revisions(); }

void ForgetSnapshot(int slot) {
    if (slot < 0 || slot >= coop::players::kMaxPeers) return;
    g_snap[slot].clear();
    g_snapSet[slot] = false;
}

void OwedTo(int slot, std::vector<Owed>& out) {
    if (slot < 0 || slot >= coop::players::kMaxPeers) return;
    // A slot with no snapshot (its world-ready came without a cut of its own: a re-announce after a world change) is
    // owed what the host's last disk save does not hold.
    const Snapshot& then = g_snapSet[slot] ? g_snap[slot] : g_disk;
    for (const auto& kv : g_boards) {
        if (kv.second.rev == 0) continue;
        const auto it = then.find(kv.first);
        if (Newer(kv.second.rev, it == then.end() ? 0u : it->second)) out.push_back(Owed{kv.first, kv.second.rev});
    }
}

Got Capture(BoardKey b, uint64_t nowMs, Picture& out) {
    if (const Adapter* const streamed = Find(b.kind); streamed && streamed->streamRev) return CaptureStreamed(*streamed, b, nowMs, out);
    const auto it = g_boards.find(b);
    // The cache is the picture of the board's current revision. A board nobody has written this session (revision 0)
    // may still have been changed by the game's own hand, so its cache is only as good as one interval.
    if (it != g_boards.end() && it->second.cached && it->second.cacheRev == it->second.rev &&
        (it->second.rev != 0 || nowMs - it->second.lastCaptureMs < kBoardIntervalMs)) {
        out.bytes = it->second.cache;
        out.rev = it->second.rev;
        return Got::Ok;
    }
    const Adapter* a = Find(b.kind);
    if (!a) return Got::NoObject;
    if (it != g_boards.end() && it->second.lastCaptureMs != 0 && nowMs - it->second.lastCaptureMs < kBoardIntervalMs)
        return Got::Soon;
    void* const obj = a->resolve(b.key);
    B::Bytes bytes;
    if (!obj || !a->capture || !a->capture(obj, bytes) || bytes.empty()) return Got::NoObject;
    Board& x = g_boards[b];  // an entry exists only for an object that resolved
    x.cache = std::make_shared<const B::Bytes>(std::move(bytes));
    x.cacheRev = x.rev;
    x.cached = true;
    x.lastCaptureMs = nowMs;
    out.bytes = x.cache;
    out.rev = x.rev;
    return Got::Ok;
}

size_t StreamedBytes(BoardKey b) {
    const auto it = g_boards.find(b);
    return it == g_boards.end() ? 0 : it->second.streamBytes;
}

void Cache(BoardKey b, B::BytesPtr bytes, uint32_t rev, uint64_t nowMs) {
    Board& x = g_boards[b];
    x.cache = std::move(bytes);
    x.cacheRev = rev;
    x.cached = true;
    x.lastCaptureMs = nowMs;
}

// The fan-out leaves the author out, as MTA's relay of an element-data write leaves its source player out (CGame.cpp:2766-2768).
void MarkChanged(BoardKey b, int author) {
    Board& x = g_boards[b];
    x.dirty = true;
    x.author = author;
}

void TakeDue(uint64_t nowMs, int peers, std::vector<Due>& out) {
    for (auto& kv : g_boards) {
        Board& x = kv.second;
        if (!x.dirty) continue;
        const size_t bytes = x.cache ? x.cache->size() : 0;
        if (x.lastFanoutMs != 0 && nowMs - x.lastFanoutMs < coop::content_budget::FanoutIntervalMs(nowMs, bytes, peers)) continue;
        x.dirty = false;
        x.lastFanoutMs = nowMs;
        out.push_back(Due{kv.first, x.author});
    }
}

void NoteAnnounced(BoardKey b, uint32_t rev, uint8_t endingSlot, uint8_t mySlot, uint64_t nowMs) {
    if (g_boards.find(b) == g_boards.end()) DropOldestAnnounceOnly();
    Board& x = g_boards[b];
    const bool newer = !x.hasAnnounced || Newer(rev, x.announced);
    if (newer) {
        x.hasAnnounced = true;
        x.announced = rev;
        x.announcedAtMs = nowMs;
        x.boundSaid = false;
    }
    // The author of the revision never waits for a copy of its own board: its board IS the host's.
    if (endingSlot == mySlot) x.applied = rev;
}

void NoteApplied(BoardKey b, uint32_t rev) {
    Board& x = g_boards[b];
    if (!Newer(x.applied, rev)) x.applied = rev;  // an older copy never moves it back
}

bool Heard(BoardKey b, uint32_t rev) {
    const auto it = g_boards.find(b);
    return it != g_boards.end() && it->second.hasAnnounced && !Newer(rev, it->second.announced);
}

bool AnnouncedNewerThan(BoardKey b, uint32_t rev) {
    const auto it = g_boards.find(b);
    return it != g_boards.end() && it->second.hasAnnounced && Newer(it->second.announced, rev);
}

void Forget(BoardKey b) {
    const auto it = g_boards.find(b);
    if (it == g_boards.end()) return;
    Board& x = it->second;
    if (x.rev == 0 && !x.cached && !x.dirty) {
        g_boards.erase(it);
        return;
    }
    x.hasAnnounced = false;
    x.announced = 0;
    x.applied = 0;
    x.boundSaid = false;
}

size_t RowCount() { return g_boards.size(); }

void Settle(BoardKey b) {
    if (dev::Red().gateOpenOff) return;   // the drill's red (never set in play): a copy's end opens nothing
    const auto it = g_boards.find(b);
    if (it == g_boards.end() || !it->second.hasAnnounced) return;
    it->second.applied = it->second.announced;
}

// Divergence from MTA, whose server takes an element-data write last-write-wins and checks no version (CGame.cpp:2715-2790):
// the host numbers each picture, and a pen-down waits for the host's copy of the newest one.
bool GateBlocked(BoardKey b, uint64_t nowMs, int peers) {
    if (dev::Red().revOff) return false;   // the drill's red (never set in play): no pen-down waits for the host's copy
    const auto it = g_boards.find(b);
    if (it == g_boards.end() || !it->second.hasAnnounced) return false;
    Board& x = it->second;
    if (!Newer(x.announced, x.applied)) return false;
    // A liveness bound, never the normal exit: the board's fan-out to every peer at a quarter of the egress floor, twice
    // over, and the pacing between two fan-outs. It opens the gate only when no fate of the copy ever arrived (a lost event).
    const uint64_t n = static_cast<uint64_t>(std::max(1, peers));
    const uint64_t boundMs = 2 * kLargestPictureBytes * n * 1000 / kQuarterFloorBps + kBoardIntervalMs;
    if (nowMs - x.announcedAtMs < boundMs) return true;
    if (!x.boundSaid) {
        x.boundSaid = true;
        UE_LOGW("object_content: the gate of a board (kind %u) opened by its liveness bound after %llu ms: no fate of the "
                "host's copy was seen", static_cast<unsigned>(b.kind), static_cast<unsigned long long>(boundMs));
    }
    x.applied = x.announced;
    return false;
}

void Clear() {
    g_boards.clear();
    g_disk.clear();
    for (int i = 0; i < coop::players::kMaxPeers; ++i) ForgetSnapshot(i);
}

}  // namespace coop::object_content::detail::state

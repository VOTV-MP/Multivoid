// coop/net/bulk/bulk_send.cpp -- see coop/net/bulk/bulk_send.h.

#include "coop/net/bulk/bulk_send.h"

#include "coop/net/bulk/bulk_log.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <utility>

namespace coop::net::bulk {
namespace {

// A client's pacing, half of the host's flood buckets (bulk_receive.cpp): 8 Begins plus Ends a second with a burst of
// 16, 4 MiB a second with a burst of 16 MiB. The host's own connections are not paced here.
constexpr double kPaceMsgPerSec = 8.0;
constexpr double kPaceMsgBurst = 16.0;
constexpr double kPaceBytesPerSec = 4.0 * 1024.0 * 1024.0;
constexpr double kPaceBytesBurst = 16.0 * 1024.0 * 1024.0;

constexpr size_t kFinishedKept = 64;  // final statuses Status can still answer for
constexpr uint64_t kLastId = 0xFFFFFFFFull;

std::atomic<BulkSender*> g_current{nullptr};

// The log lines the bulk drill reads, each one text in one place.
constexpr char kSendEndedLine[] = "bulk: send stream %u type %u slot %d %s%s%s (%llu/%llu B)";
constexpr char kHoldLine[] = "bulk: [dev] holdAtPct=%u -- stream %u HELD at %u/%u chunks; the link stays up";
constexpr char kBegunLine[] = "bulk: stream %u type %u to slot %d begun: %u B on the wire, %u raw%s";
constexpr char kClassSwitchLine[] = "bulk: class switch %d -> %d";
constexpr char kConnClosedLine[] = "bulk: connection %u closed: %d streams, %d queued dropped";

// A token bucket that is read before a send and paid after it: an admission refusal must cost the pacing nothing,
// which IntentBucket (take-and-spend in one step) cannot give.
struct Pacer {
    double   tokens = 0.0;
    uint64_t lastMs = 0;
    bool     primed = false;

    void Refill(double perSec, double burst, uint64_t nowMs) {
        if (!primed) {
            tokens = burst;
            primed = true;
        } else if (nowMs > lastMs) {
            tokens = std::min(burst, tokens + perSec * static_cast<double>(nowMs - lastMs) / 1000.0);
        }
        lastMs = nowMs;
    }
};

}  // namespace

struct BulkSender::Entry {
    uint32_t        handle = 0;
    uint32_t        connection = 0;
    TypeId          type = 0;
    const TypeSpec* spec = nullptr;
    uint8_t         meta[kMetaBytes] = {};
    BytesPtr        raw;
    BytesPtr        wire;
    SendOptions     opts;
    SendState       state = SendState::Queued;
    bool            prepared = false;
    bool            heldSaid = false;
    bool            held = false;
    bool            deflated = false;
    uint32_t        id = 0;
    uint32_t        crc = 0;
    uint32_t        rawBytes = 0;
    uint32_t        totalBytes = 0;
    uint32_t        nextChunk = 0;
    uint32_t        chunkCount = 0;
    uint64_t        sentBytes = 0;
    uint32_t        group = 0;         // the SendToReady group sharing this stream's CRC and deflate; 0 = none
    bool            groupHeld = false;  // still counted in that group
};

struct BulkSender::Conn {
    // A Begin the transport accepted whose End has not come. `handle` is 0 once the stream ended on this side first (a
    // cancel): the End is still awaited, and the type's next Begin waits for it.
    struct Outstanding {
        uint32_t id = 0;
        TypeId   type = 0;
        uint32_t handle = 0;
    };
    // A message ahead of the chunks: an End, or the dev chunk that follows an abort End.
    struct OutMsg {
        WireKind kind = WireKind::End;
        Bytes    payload;
    };

    Peer                                 peer;
    uint64_t                             nextId = 1;
    bool                                 exhaustedSaid = false;
    bool                                 strayEndSaid = false;
    std::vector<std::unique_ptr<Entry>>  entries;      // live streams in arrival order
    std::vector<Outstanding>             outstanding;
    std::deque<OutMsg>                   out;
    Pacer                                msgPace;
    Pacer                                bytePace;
    uint32_t                             lastHandle = 0;
    int                                  lastClass = -1;

    int OutstandingOf(TypeId t) const {
        int n = 0;
        for (const Outstanding& o : outstanding) n += o.type == t ? 1 : 0;
        return n;
    }
    // Both buckets hold enough for this message; paid only by Spend, once the transport took it.
    bool Allow(uint64_t nowMs, bool message, size_t bytes) {
        if (peer.fromClient) return true;
        msgPace.Refill(kPaceMsgPerSec, kPaceMsgBurst, nowMs);
        bytePace.Refill(kPaceBytesPerSec, kPaceBytesBurst, nowMs);
        return (!message || msgPace.tokens >= 1.0) && bytePace.tokens >= static_cast<double>(bytes);
    }
    void Spend(bool message, size_t bytes) {
        if (peer.fromClient) return;
        if (message) msgPace.tokens -= 1.0;
        bytePace.tokens -= static_cast<double>(bytes);
    }
};

BulkSender::BulkSender(const TypeRegistry& types, BulkWorker& worker)
    : types_(types), worker_(worker), scratch_(sizeof(BulkChunkHeader) + kBulkChunkBytes) {}

BulkSender::~BulkSender() {
    if (g_current.load() == this) g_current.store(nullptr);
}

void BulkSender::SetHooks(Hooks hooks) { hooks_ = std::move(hooks); }

BulkSender::Conn& BulkSender::ConnFor_(const Peer& peer) {
    std::unique_ptr<Conn>& slot = conns_[peer.connection];
    if (!slot) {
        slot = std::make_unique<Conn>();
        slot->peer = peer;
    }
    return *slot;
}

void BulkSender::RingPush_(Handle h, const SendStatus& st) {
    finished_.emplace_back(h.value, st);
    while (finished_.size() > kFinishedKept) finished_.pop_front();
}

// A stream refused before it was queued: it has a handle and a final status, and its callback comes at the next Tick.
void BulkSender::RefuseNow_(Handle h, const SendOptions& opts, Reason why, uint64_t total) {
    SendStatus st;
    st.state = SendState::Refused;
    st.reason = why;
    st.totalBytes = total;
    RingPush_(h, st);
    if (opts.onEnd) fire_.push_back(Fire{h, st, opts.onEnd});
    BULK_LOGW("bulk: send refused locally (%s), %llu B", ReasonName(why), static_cast<unsigned long long>(total));
}

SendStatus BulkSender::StatusOf_(const Entry& e) const {
    SendStatus st;
    st.state = e.state;
    st.id = e.id;
    st.sentBytes = e.sentBytes;
    st.totalBytes = e.prepared ? e.totalBytes : (e.raw ? e.raw->size() : 0);
    st.held = e.held;
    return st;
}

Handle BulkSender::Send(int slot, TypeId type, const uint8_t* meta, BytesPtr bytes, const SendOptions& opts) {
    return Send_(slot, type, meta, std::move(bytes), opts, 0);
}

Handle BulkSender::Send_(int slot, TypeId type, const uint8_t* meta, BytesPtr bytes, const SendOptions& opts,
                         uint32_t group) {
    const Handle h{nextHandle_++};
    const uint64_t size = bytes ? bytes->size() : 0;
    // A worker that never started would leave every stream preparing forever: nothing is queued, nothing sticks.
    if (worker_.Failed()) {
        RefuseNow_(h, opts, Reason::Busy, size);
        return h;
    }
    const TypeSpec* spec = types_.Find(type);
    if (!spec) {
        RefuseNow_(h, opts, Reason::UnknownType, size);
        return h;
    }
    const Peer peer = hooks_.peerOf ? hooks_.peerOf(slot) : Peer{};
    if (peer.connection == 0) {
        RefuseNow_(h, opts, Reason::Leaving, size);
        return h;
    }
    const uint8_t direction = peer.fromClient ? kHostToClient : kClientToHost;
    if ((spec->directions & direction) == 0 && !(misbehave_ && opts.skipLocalDirection)) {
        RefuseNow_(h, opts, Reason::Direction, size);
        return h;
    }
    const bool skipBound = devOptions_ && opts.skipLocalBound;
    if (!bytes || size > 0xFFFFFFFFull ||
        (!skipBound && ((size == 0 && !spec->emptyAllowed) || size > spec->maxRawBytes))) {
        RefuseNow_(h, opts, Reason::Bound, size);
        return h;
    }

    Conn& c = ConnFor_(peer);
    // A newer stream with the same coalesce key replaces a queued, unstarted one.
    if (opts.coalesceKey.set) {
        for (auto& up : c.entries) {
            const bool unstarted = up->state == SendState::Queued || up->state == SendState::Preparing;
            if (unstarted && up->type == type && up->opts.coalesceKey == opts.coalesceKey) {
                Terminate_(c, up.get(), SendState::Cancelled, Reason::Abort);
                break;
            }
        }
    }
    // At most kQueuedPerType unstarted per (connection, type): the oldest is refused to make room.
    for (;;) {
        size_t unstarted = 0;
        Entry* oldest = nullptr;
        for (auto& up : c.entries) {
            if (up->type != type || (up->state != SendState::Queued && up->state != SendState::Preparing)) continue;
            ++unstarted;
            if (!oldest) oldest = up.get();
        }
        if (unstarted < kQueuedPerType) break;
        Terminate_(c, oldest, SendState::Refused, Reason::Busy);
    }

    auto e = std::make_unique<Entry>();
    e->handle = h.value;
    e->connection = peer.connection;
    e->type = type;
    e->spec = spec;
    if (meta) std::memcpy(e->meta, meta, kMetaBytes);
    e->raw = std::move(bytes);
    e->opts = opts;
    if (group != 0) {
        e->group = group;
        e->groupHeld = true;
        ++groups_[group].members;
    }
    byHandle_[h.value] = e.get();
    c.entries.push_back(std::move(e));
    return h;
}

// One buffer to several peers: the streams form a group, so the CRC and the deflate run once on the worker and every
// stream takes that outcome (a 15-peer fan-out of a picture is one job, not fifteen).
std::vector<Handle> BulkSender::SendToReady(TypeId type, const uint8_t* meta, BytesPtr bytes, const SendOptions& opts) {
    std::vector<Peer> peers;
    if (hooks_.readyPeers) hooks_.readyPeers(peers);
    std::vector<Handle> out;
    out.reserve(peers.size());
    const uint32_t group = peers.size() > 1 ? nextGroup_++ : 0;
    for (const Peer& p : peers) out.push_back(Send_(p.slot, type, meta, bytes, opts, group));
    return out;
}

// A stream leaves its group once it has taken the outcome or ended without it; the last one out erases the group.
void BulkSender::LeaveGroup_(Entry& e) {
    if (!e.groupHeld) return;
    e.groupHeld = false;
    auto g = groups_.find(e.group);
    if (g != groups_.end() && --g->second.members == 0) groups_.erase(g);
}

SendStatus BulkSender::Status(Handle h) const {
    auto it = byHandle_.find(h.value);
    if (it != byHandle_.end()) return StatusOf_(*it->second);
    for (const auto& f : finished_)
        if (f.first == h.value) return f.second;
    return SendStatus{};
}

size_t BulkSender::LiveStreams() const { return byHandle_.size(); }

bool BulkSender::Cancel(Handle h) {
    auto it = byHandle_.find(h.value);
    if (it == byHandle_.end()) return false;
    Entry* e = it->second;
    // MTA CLatentSendQueue.cpp:174-178: "Too late to cancel" once the last packet is out. A Sent stream has every chunk
    // in the ordered lane already, so an abort End behind them would reach a receiver that is applying it: no End, and
    // the handle waits for the receiver's own.
    if (e->state == SendState::Sent) return false;
    auto ci = conns_.find(e->connection);
    if (ci == conns_.end()) return false;
    CancelEntry_(*ci->second, *e, Reason::Abort);
    FlushFires_();
    return true;
}

// A stream reaches its final state: its buffers go, its status is kept for Status, its callback is queued, and an
// End still awaited for it stays in the connection's outstanding list (handle 0) so the type's next Begin waits.
void BulkSender::Terminate_(Conn& c, Entry* e, SendState final, Reason why) {
    SendStatus st = StatusOf_(*e);
    st.state = final;
    st.reason = why;
    st.held = false;
    const Handle h{e->handle};
    for (auto& o : c.outstanding)
        if (o.handle == e->handle) o.handle = 0;
    LeaveGroup_(*e);
    byHandle_.erase(e->handle);
    RingPush_(h, st);
    if (e->opts.onEnd) fire_.push_back(Fire{h, st, e->opts.onEnd});
    const char* name = final == SendState::Done ? "done" : final == SendState::Refused ? "refused" : "cancelled";
    BULK_LOGI(kSendEndedLine, st.id, static_cast<unsigned>(e->type),
            c.peer.slot, name, final == SendState::Done ? "" : ": ", final == SendState::Done ? "" : ReasonName(why),
            static_cast<unsigned long long>(st.sentBytes), static_cast<unsigned long long>(st.totalBytes));
    for (auto it = c.entries.begin(); it != c.entries.end(); ++it) {
        if (it->get() == e) {
            c.entries.erase(it);
            break;
        }
    }
}

// The sender's own End for a stream the transport already took the Begin of and is still handing chunks of: it follows
// that stream's chunks, so it goes in the out queue in order (MTA's SendCancelNotification, CLatentSendQueue.cpp:298-312,
// rides the same ordered channel). A bounded few: one per started stream. The dev chunk (chunkAfterCancel) follows it.
void BulkSender::QueueAbort_(Conn& c, Entry& e, Reason why) {
    Conn::OutMsg end;
    end.kind = WireKind::End;
    const BulkEndPayload p{e.id, kWhoseSender, static_cast<uint8_t>(why), 0};
    end.payload.assign(reinterpret_cast<const uint8_t*>(&p), reinterpret_cast<const uint8_t*>(&p) + sizeof(p));
    c.out.push_back(std::move(end));
    if (misbehave_ && e.opts.chunkAfterCancel && e.wire && e.nextChunk < e.chunkCount) {
        const size_t off = static_cast<size_t>(e.nextChunk) * kBulkChunkBytes;
        const size_t len = std::min<size_t>(e.wire->size() - off, kBulkChunkBytes);
        const BulkChunkHeader hdr{e.id, e.nextChunk};
        Conn::OutMsg chunk;
        chunk.kind = WireKind::Chunk;
        chunk.payload.resize(sizeof(hdr) + len);
        std::memcpy(chunk.payload.data(), &hdr, sizeof(hdr));
        std::memcpy(chunk.payload.data() + sizeof(hdr), e.wire->data() + off, len);
        c.out.push_back(std::move(chunk));
    }
}

void BulkSender::CancelEntry_(Conn& c, Entry& e, Reason why) {
    if (e.state == SendState::Sending) QueueAbort_(c, e, why);
    Terminate_(c, &e, SendState::Cancelled, why);
}

bool BulkSender::QueueEnd(const Peer& peer, const BulkEndPayload& end) {
    Conn& c = ConnFor_(peer);
    if (c.out.size() >= kOutLimit) return false;
    Conn::OutMsg m;
    m.kind = WireKind::End;
    m.payload.assign(reinterpret_cast<const uint8_t*>(&end), reinterpret_cast<const uint8_t*>(&end) + sizeof(end));
    c.out.push_back(std::move(m));
    return true;
}

// The receiver's End about one of our streams. It must name a stream whose Begin the transport took: anything else
// (unknown, a duplicate, an `applied` before the last chunk was handed over) breaks the one rule the receiver itself
// keeps, so a client's is a violation and the host's is logged once and ignored.
void BulkSender::OnInboundEnd(const Peer& peer, const BulkEndPayload& end) {
    auto ci = conns_.find(peer.connection);
    Conn::Outstanding* match = nullptr;
    if (ci != conns_.end())
        for (auto& o : ci->second->outstanding)
            if (o.id == end.id) match = &o;
    Entry* e = nullptr;
    if (match && match->handle != 0) {
        auto it = byHandle_.find(match->handle);
        if (it != byHandle_.end()) e = it->second;
    }
    const bool early = e && end.reason == static_cast<uint8_t>(Reason::Applied) && e->state == SendState::Sending;
    if (!match || early) {
        if (peer.fromClient) {
            if (hooks_.violation)
                hooks_.violation(peer, Violation::Malformed, match ? "bulk applied before the last chunk" : "bulk end for no stream");
        } else {
            bool& said = ci != conns_.end() ? ci->second->strayEndSaid : strayEndSaid_;
            if (!said) {
                said = true;
                BULK_LOGW("bulk: host End for stream %u is not ours (%s) -- ignored", end.id,
                        match ? "applied before the last chunk" : "no such stream");
            }
        }
        return;
    }
    Conn& c = *ci->second;
    const Reason why = static_cast<Reason>(end.reason);
    const uint32_t handle = match->handle;
    c.outstanding.erase(std::remove_if(c.outstanding.begin(), c.outstanding.end(),
                                       [&](const Conn::Outstanding& o) { return o.id == end.id; }),
                        c.outstanding.end());
    if (handle == 0 || !e) return;  // we ended it first; the End was only awaited
    if (why == Reason::Applied) Terminate_(c, e, SendState::Done, Reason::Applied);
    else Terminate_(c, e, SendState::Refused, why);
}

// The worker takes each type's oldest unstarted stream: its CRC, and its deflate when the type allows it. An empty
// stream has nothing to do and is prepared at once. A non-preWorld type waits for its peer's world.
void BulkSender::SubmitPrepares_(Conn& c) {
    bool seen[kMaxTypes] = {};
    for (auto& up : c.entries) {
        Entry& e = *up;
        if (e.state != SendState::Queued && e.state != SendState::Preparing) continue;
        if (seen[e.type]) continue;
        seen[e.type] = true;
        if (e.state != SendState::Queued) continue;
        if (!e.spec->preWorld && !(hooks_.worldReady && hooks_.worldReady(c.peer))) continue;
        e.state = SendState::Preparing;
        if (e.raw->empty()) {
            e.wire = e.raw;
            e.totalBytes = 0;
            e.rawBytes = 0;
            e.crc = 0;
            e.chunkCount = 0;
            e.prepared = true;
            LeaveGroup_(e);
            continue;
        }
        // One job per group: the first stream submits it, the others wait on it (or take the outcome it already left).
        if (e.group != 0) {
            Group& g = groups_[e.group];
            if (g.done) {
                PostPrepared_(Prepared{e.handle, 0, g.outcome});
                continue;
            }
            g.waiters.push_back(e.handle);
            if (g.submitted) continue;
            g.submitted = true;
        }
        SendJob job;
        job.raw = e.raw;
        job.allowDeflate = e.spec->allowDeflate;
        job.corruptAfterCrc = devOptions_ && e.opts.corruptAfterCrc;
        job.priority = e.spec->priority;
        const uint32_t handle = e.handle;
        const uint32_t group = e.group;
        job.done = [this, handle, group](SendOutcome&& out) { PostPrepared_(Prepared{handle, group, std::move(out)}); };
        worker_.SubmitSend(std::move(job));
    }
}

void BulkSender::PostPrepared_(Prepared&& p) {
    {
        std::lock_guard<std::mutex> lk(resultsMu_);
        results_.push_back(std::move(p));
    }
    resultsPending_.store(true, std::memory_order_release);
}

// A finished outcome becomes the stream's wire form, or ends it.
void BulkSender::ApplyOutcome_(Entry& e, const SendOutcome& out) {
    Conn& c = *conns_[e.connection];
    if (!out.ok) {
        Terminate_(c, &e, SendState::Refused, Reason::Busy);
        return;
    }
    e.wire = out.wire;
    e.rawBytes = out.rawBytes;
    e.crc = out.crc;
    e.deflated = out.deflated;
    e.totalBytes = static_cast<uint32_t>(e.wire->size());
    e.chunkCount = (e.totalBytes + kBulkChunkBytes - 1) / kBulkChunkBytes;
    // The wire form must fit the type's bound: raw bytes that would not deflate can be over it though they were
    // under the raw bound.
    if (!(devOptions_ && e.opts.skipLocalBound) && e.totalBytes > e.spec->maxBytes) {
        Terminate_(c, &e, SendState::Refused, Reason::Bound);
        return;
    }
    e.prepared = true;
    // The deflated form replaces the raw buffer: holding both would be raw + 7/8 raw until the last chunk. A buffer
    // other streams or the caller share stays alive through their own references.
    if (e.wire != e.raw) e.raw.reset();
    LeaveGroup_(e);
}

void BulkSender::DrainPrepared_() {
    std::deque<Prepared> take;
    {
        std::lock_guard<std::mutex> lk(resultsMu_);
        take.swap(results_);
        resultsPending_.store(false, std::memory_order_release);
    }
    for (Prepared& p : take) {
        if (p.group != 0) {
            auto g = groups_.find(p.group);
            if (g == groups_.end()) continue;  // every stream of the group ended while the job ran
            g->second.done = true;
            g->second.outcome = p.outcome;
            std::vector<uint32_t> waiters;
            waiters.swap(g->second.waiters);
            for (const uint32_t handle : waiters) {
                auto it = byHandle_.find(handle);
                if (it == byHandle_.end() || it->second->state != SendState::Preparing || it->second->prepared) continue;
                ApplyOutcome_(*it->second, p.outcome);
            }
            continue;
        }
        auto it = byHandle_.find(p.handle);
        if (it == byHandle_.end()) continue;  // cancelled while it was being prepared
        Entry& e = *it->second;
        if (e.state != SendState::Preparing || e.prepared) continue;
        ApplyOutcome_(e, p.outcome);
    }
}

bool BulkSender::BeginAllowed_(const Conn& c, const Entry& e) const {
    if (c.nextId >= kLastId) return false;
    if (!e.spec->preWorld && !(hooks_.worldReady && hooks_.worldReady(c.peer))) return false;
    const int open = c.OutstandingOf(e.type);
    return open == 0 || (misbehave_ && e.opts.secondOutstanding);
}

// The dev hold: no more chunks once this share of them is out, the link and the beacon left alive.
bool BulkSender::HeldNow_(Entry& e) {
    if (!devOptions_ || e.opts.holdAtPct == 0) return false;
    const uint32_t stallAfter = static_cast<uint32_t>(static_cast<uint64_t>(e.chunkCount) * e.opts.holdAtPct / 100);
    if (stallAfter == 0 || e.nextChunk < stallAfter) return false;
    if (!e.heldSaid) {
        e.heldSaid = true;
        BULK_LOGW(kHoldLine,
                static_cast<unsigned>(e.opts.holdAtPct), e.id, e.nextChunk, e.chunkCount);
    }
    return true;
}

// The lowest rank goes first. Dev, behind the rows: a stream marked secondOutstanding begins ahead of its type's open
// stream's chunks (the drill's boundary leg needs its Begin to reach the receiver mid-stream), and the red priorityOff
// gives every stream one rank, so the oldest goes first.
int BulkSender::Rank_(const Entry& e) const {
    if (reds_.priorityOff) return 0;
    if (misbehave_ && e.opts.secondOutstanding && e.state != SendState::Sending) return 0;
    return e.spec->priority + 1;
}

// The next message to hand over, by priority between this connection's streams: a prepared stream's Begin, or a
// started stream's next chunk. Only a type's oldest unstarted stream may Begin. The lowest rank (the priority number,
// Rank_) wins, and the older stream wins a tie.
BulkSender::Entry* BulkSender::PickNext_(Conn& c) {
    Entry* best = nullptr;
    bool seen[kMaxTypes] = {};
    for (auto& up : c.entries) {
        Entry& e = *up;
        bool candidate = false;
        if (e.state == SendState::Queued || e.state == SendState::Preparing) {
            if (seen[e.type]) continue;
            seen[e.type] = true;
            if (c.nextId >= kLastId && !c.exhaustedSaid) {
                c.exhaustedSaid = true;
                BULK_LOGW("bulk: connection %u has used every stream id -- no more streams on it", c.peer.connection);
            }
            candidate = e.prepared && BeginAllowed_(c, e);
        } else if (e.state == SendState::Sending && e.nextChunk < e.chunkCount) {
            e.held = HeldNow_(e);
            candidate = !e.held;
        }
        if (candidate && (!best || Rank_(e) < Rank_(*best))) best = &e;
    }
    return best;
}

bool BulkSender::SendBegin_(Conn& c, Entry& e, uint64_t nowMs) {
    BulkBeginPayload b{};
    const uint64_t id = c.nextId + ((misbehave_ && e.opts.skipIdOnce) ? 1 : 0);
    b.id = static_cast<uint32_t>(id);
    b.type = e.type;
    b.flags = e.deflated ? kFlagDeflated : 0;
    b.totalBytes = e.totalBytes;
    b.rawBytes = e.rawBytes;
    b.crc32 = e.crc;
    std::memcpy(b.meta, e.meta, kMetaBytes);
    if (!c.Allow(nowMs, true, sizeof(b))) return false;
    if (!hooks_.send || !hooks_.send(c.peer, WireKind::Begin, &b, static_cast<int>(sizeof(b)))) return false;
    c.Spend(true, sizeof(b));
    c.nextId = id + 1;
    e.id = b.id;
    c.outstanding.push_back(Conn::Outstanding{b.id, e.type, e.handle});
    if (hooks_.beginSent) hooks_.beginSent(c.peer, e.type, b.id);
    BULK_LOGI(kBegunLine, b.id, static_cast<unsigned>(e.type),
            c.peer.slot, e.totalBytes, e.rawBytes, e.deflated ? ", deflated" : "");
    if (e.chunkCount == 0) {
        e.state = SendState::Sent;
        e.raw.reset();
        e.wire.reset();
    } else {
        e.state = SendState::Sending;
    }
    return true;
}

bool BulkSender::SendChunk_(Conn& c, Entry& e, uint64_t nowMs) {
    const size_t off = static_cast<size_t>(e.nextChunk) * kBulkChunkBytes;
    const size_t len = std::min<size_t>(e.wire->size() - off, kBulkChunkBytes);
    const size_t total = sizeof(BulkChunkHeader) + len;
    if (!c.Allow(nowMs, false, total)) return false;
    // The Save's share (bulk_share.h): a Picture chunk for another connection waits while a Save streams to a joiner,
    // until its share of that link's measured delivery has room. Read before the send, paid after it.
    const bool shared = Share::Holds(e.type) && SaveStreamingElsewhere_(c);
    if (shared && !share_.Allows(e.type, c.peer.connection, true, hooks_.goodputBps ? hooks_.goodputBps(c.peer) : 0, total, nowMs))
        return false;
    // Admission before the copy: a link that is full refuses here at no cost, instead of after a 56 KiB copy each tick.
    if (hooks_.admits && !hooks_.admits(c.peer, total)) return false;
    const BulkChunkHeader hdr{e.id, e.nextChunk};
    std::memcpy(scratch_.data(), &hdr, sizeof(hdr));
    std::memcpy(scratch_.data() + sizeof(hdr), e.wire->data() + off, len);
    if (!hooks_.send || !hooks_.send(c.peer, WireKind::Chunk, scratch_.data(), static_cast<int>(total))) return false;
    c.Spend(false, total);
    if (shared) share_.Spend(c.peer.connection, total);
    ++e.nextChunk;
    e.sentBytes += len;
    if (e.nextChunk == e.chunkCount) {
        // Every chunk is handed over: the buffers go now, the stream waits for the receiver's End.
        e.state = SendState::Sent;
        e.raw.reset();
        e.wire.reset();
    }
    return true;
}

// Whether a Save stream of ANOTHER connection is on its way: begun, and not yet answered by the joiner's End.
bool BulkSender::SaveStreamingElsewhere_(const Conn& c) const {
    for (const auto& kv : conns_) {
        if (kv.second.get() == &c) continue;
        for (const auto& up : kv.second->entries)
            if (up->type == kTypeSave && (up->state == SendState::Sending || up->state == SendState::Sent)) return true;
    }
    return false;
}

// One connection's turn: the Ends first (a refused one stays first), then up to kChunksPerTick chunks interleaved with
// Begins by priority. A send that admission refuses ends the turn.
void BulkSender::Pump_(Conn& c, uint64_t nowMs) {
    while (!c.out.empty()) {
        Conn::OutMsg& m = c.out.front();
        const bool message = m.kind != WireKind::Chunk;
        if (!c.Allow(nowMs, message, m.payload.size())) return;
        if (!hooks_.send || !hooks_.send(c.peer, m.kind, m.payload.data(), static_cast<int>(m.payload.size()))) return;
        c.Spend(message, m.payload.size());
        c.out.pop_front();
    }
    int chunks = 0;
    for (int guard = 0; chunks < kChunksPerTick && guard < 64; ++guard) {
        Entry* e = PickNext_(c);
        if (!e) return;
        const int cls = e->spec->priority;
        if (c.lastHandle != 0 && c.lastHandle != e->handle && cls < c.lastClass) {
            auto last = byHandle_.find(c.lastHandle);
            if (last != byHandle_.end() && last->second->state == SendState::Sending &&
                last->second->nextChunk < last->second->chunkCount) {
                BULK_LOGI(kClassSwitchLine, c.lastClass, cls);
                Events().lastSwitchFrom.store(c.lastClass, std::memory_order_relaxed);
                Events().lastSwitchTo.store(cls, std::memory_order_relaxed);
                Events().classSwitches.fetch_add(1, std::memory_order_acq_rel);
            }
        }
        c.lastHandle = e->handle;
        c.lastClass = cls;
        if (e->state == SendState::Sending) {
            if (!SendChunk_(c, *e, nowMs)) return;
            ++chunks;
        } else if (!SendBegin_(c, *e, nowMs)) {
            return;
        }
    }
}

void BulkSender::FlushFires_() {
    if (flushing_) return;
    flushing_ = true;
    while (!fire_.empty()) {
        std::vector<Fire> take;
        take.swap(fire_);
        // A customer's fault in its own callback must not leave `flushing_` set or skip the other streams' callbacks.
        for (Fire& f : take) {
            if (!f.cb) continue;
            try {
                f.cb(f.handle, f.status);
            } catch (...) {
                BULK_LOGE("bulk: stream %u -- an end callback threw; the stream is over anyway", f.status.id);
            }
        }
    }
    flushing_ = false;
}

bool BulkSender::Idle() const {
    if (resultsPending_.load(std::memory_order_acquire) || !fire_.empty()) return false;
    for (const auto& kv : conns_)
        if (!kv.second->entries.empty() || !kv.second->out.empty()) return false;
    return true;
}

void BulkSender::Tick(uint64_t nowMs) {
    if (resultsPending_.load(std::memory_order_acquire)) DrainPrepared_();
    for (auto& kv : conns_) {
        Conn& c = *kv.second;
        if (c.entries.empty() && c.out.empty()) continue;
        SubmitPrepares_(c);
        Pump_(c, nowMs);
    }
    FlushFires_();
}

void BulkSender::OnDisconnect(uint32_t connection) {
    auto ci = conns_.find(connection);
    if (ci == conns_.end()) return;
    Conn& c = *ci->second;
    int streams = 0, queued = 0;
    std::vector<Entry*> all;
    for (auto& up : c.entries) all.push_back(up.get());
    for (Entry* e : all) {
        if (reds_.disconnectKeep) break;  // dev red: the closed connection's streams are left as they are
        if (e->state == SendState::Sending || e->state == SendState::Sent) ++streams;
        else ++queued;
        Terminate_(c, e, SendState::Cancelled, Reason::Leaving);
    }
    BULK_LOGI(kConnClosedLine, connection, streams, queued);
    Events().lastClosedStreams.store(streams, std::memory_order_relaxed);
    Events().connClosed.fetch_add(1, std::memory_order_acq_rel);
    if (reds_.disconnectKeep) return;  // the connection and its streams stay in the table
    share_.Forget(connection);
    conns_.erase(ci);
    FlushFires_();
}

void BulkSender::NoteWorldChange() {
    for (auto& kv : conns_) {
        Conn& c = *kv.second;
        std::vector<Entry*> all;
        // A Sent stream is past cancelling (its last chunk is out): the receiver judges it against its own world.
        for (auto& up : c.entries)
            if (!up->spec->preWorld && up->state != SendState::Sent) all.push_back(up.get());
        for (Entry* e : all) CancelEntry_(c, *e, Reason::World);
    }
    FlushFires_();
}

void BulkSender::EndAll() {
    for (auto& kv : conns_) {
        Conn& c = *kv.second;
        std::vector<Entry*> all;
        for (auto& up : c.entries) all.push_back(up.get());
        for (Entry* e : all) Terminate_(c, e, SendState::Cancelled, Reason::Leaving);
    }
    share_ = Share{};
    conns_.clear();
    groups_.clear();
    {
        std::lock_guard<std::mutex> lk(resultsMu_);
        results_.clear();
        resultsPending_.store(false, std::memory_order_release);
    }
    FlushFires_();
}

void SetCurrentSender(BulkSender* sender) { g_current.store(sender); }

Handle Send(int slot, TypeId type, const uint8_t* meta, BytesPtr bytes, const SendOptions& opts) {
    BulkSender* s = g_current.load();
    return s ? s->Send(slot, type, meta, std::move(bytes), opts) : Handle{};
}

std::vector<Handle> SendToReady(TypeId type, const uint8_t* meta, BytesPtr bytes, const SendOptions& opts) {
    BulkSender* s = g_current.load();
    return s ? s->SendToReady(type, meta, std::move(bytes), opts) : std::vector<Handle>{};
}

bool Cancel(Handle h) {
    BulkSender* s = g_current.load();
    return s && s->Cancel(h);
}

SendStatus Status(Handle h) {
    BulkSender* s = g_current.load();
    return s ? s->Status(h) : SendStatus{};
}

}  // namespace coop::net::bulk

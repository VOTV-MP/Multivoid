// coop/net/bulk/bulk_receive.cpp -- see coop/net/bulk/bulk_receive.h.

#include "coop/net/bulk/bulk_receive.h"

#include "bulk_receive_detail.h"  // co-located

#include "coop/net/bulk/bulk_log.h"

#include <cstdio>
#include <cstring>
#include <new>
#include <utility>
#include <vector>

namespace coop::net::bulk {
namespace {

// A client's flood buckets on the host, in receive_budget.h's shape: messages (Begins and Ends) 16 a second with a
// burst of 32, bytes 8 MiB a second with a burst of 32 MiB. An honest client paces itself at half of both.
constexpr IntentBudget kMessageBudget{32.0f, 16.0f};
constexpr IntentBudget kByteBudget{32.0f * 1024.0f * 1024.0f, 8.0f * 1024.0f * 1024.0f};

// The log lines the bulk drill reads, each one text in one place.
constexpr char kHostChunkAboveLine[] = "bulk: host chunk for stream %u above the high-water %llu -- dropped, staying";
constexpr char kStaleChunkLine[] = "bulk: stale chunk from slot %d id %u (count %u)";
constexpr char kInboxFullLine[] = "bulk: connection %u inbox full: the host's Ends are dropped";
constexpr char kConnDroppedLine[] = "bulk: connection %u dropped: %d receiving ended, %d validating marked";

// The receiver the session runs, for a reader on any thread (the join screen's progress). The mutex is what makes the
// answer safe: SetCurrentReceiver(nullptr) returns only after no reader is inside the receiver.
std::mutex g_currentMu;
BulkReceiver* g_current = nullptr;

}  // namespace

BulkReceiver::BulkReceiver(const TypeRegistry& types, BulkWorker& worker) : types_(types), worker_(worker) {}

BulkReceiver::~BulkReceiver() {
    std::lock_guard<std::mutex> lk(g_currentMu);
    if (g_current == this) g_current = nullptr;
}

void BulkReceiver::SetHooks(Hooks hooks) { hooks_ = std::move(hooks); }

BulkReceiver::Conn* BulkReceiver::ConnFor_(const Peer& peer) {
    if (closedHandles_.count(peer.connection) != 0) return nullptr;
    std::unique_ptr<Conn>& slot = conns_[peer.connection];
    if (!slot) {
        slot = std::make_unique<Conn>();
        slot->peer = peer;
        slot->budget = (peer.fromClient ? kClientBudgetBytes : kHostBudgetBytes) +
                       (devBudget_.load(std::memory_order_relaxed) ? kDevBudgetBytes : 0);
    }
    return slot.get();
}

// Both of a client's buckets are charged for every message, open or dropped (a Chunk spends bytes only): a client
// past them is a flood. A host's connection is not bucketed.
bool BulkReceiver::ChargeFlood_(Conn& c, uint64_t nowMs, bool message, size_t len) {
    if (!c.peer.fromClient) return true;
    const bool messageOk = !message || c.messages.Take(kMessageBudget, nowMs);
    const bool bytesOk = c.bytes.TakeN(kByteBudget, nowMs, static_cast<float>(len));
    return messageOk && bytesOk;
}

// Whose policy a malformed stream gets: a client's ends it, a host's never ends the client. The dev reds swap the two.
bool BulkReceiver::EndsPeer_(const Peer& peer) const {
    return peer.fromClient ? !reds_.malformedTolerate : reds_.hostMalformedLeave;
}

// A message that breaks a rule an honest sender never breaks. From a client it is a violation (bounds apply to
// clients only): the session ends the client, and the streams it held end with its connection. From the host it
// ends nothing here: the caller ends the record it names, and the game thread's drain says the client stays, through a
// tally (a host has no budget here, so a line per message would let it make the log the cost). `what` is a static
// reason; `detail`, when there is one, is the text a client's violation carries.
// MTA: CLatentReceiver::OnReceiveError (CLatentReceiver.cpp:48-56) disconnects on every receive error, whoever sent
// it; here a host's bad stream ends only its own record, because the host may cheat and we relay.
void BulkReceiver::Malformed_(Conn& c, const char* what, Pending& pend, const char* detail) {
    if (EndsPeer_(c.peer)) {
        if (c.violated) return;
        c.violated = true;
        pend.violation = true;
        pend.kind = Violation::Malformed;
        std::snprintf(pend.what, sizeof(pend.what), "%s", detail ? detail : what);
        return;
    }
    ++c.malformed;
    c.malformedWhy = what;
    dirty_.store(true, std::memory_order_release);
    Events().hostStayed.fetch_add(1, std::memory_order_acq_rel);
}

void BulkReceiver::PushOutbox_(Conn& c, OutboxEntry&& e, Pending& pend) {
    if (c.outbox.size() >= kOutboxLimit) {
        if (c.peer.fromClient) {
            if (!c.violated) {
                c.violated = true;
                pend.violation = true;
                pend.kind = Violation::Flood;
                std::snprintf(pend.what, sizeof(pend.what), "bulk outbox");
            }
        } else {
            // The oldest End is dropped and counted; an Aborted is never dropped, only its End. A dropped End leaves the
            // host's stream of that type blocked on this connection until it closes: its sender waits for the End and no
            // clock ends the wait (MTA has no reply, so it has no reply to lose). A Begin never gets here (HostFull_
            // drops it first): only the ending of a stream already in the table does, one per record.
            for (auto it = c.outbox.begin(); it != c.outbox.end(); ++it) {
                if (!it->hasEnd) continue;
                ++c.endsDropped;
                if (it->spec) it->hasEnd = false;
                else c.outbox.erase(it);
                break;
            }
        }
    }
    c.outbox.push_back(std::move(e));
    dirty_.store(true, std::memory_order_release);
}

// A host's Begin met by a full outbox is dropped here, before the table or any sink: the bound on what a host that floods
// Begins while the game thread is busy can make this side hold. The one exception to "one Apply or Aborted per Begin"
// (bulk_types.h). The id is already consumed; the drop is counted and the drain says it through the tally.
bool BulkReceiver::HostFull_(Conn& c) {
    if (c.peer.fromClient || c.outbox.size() < kOutboxLimit) return false;
    ++c.endsDropped;
    dirty_.store(true, std::memory_order_release);
    return true;
}

// A Begin refused: nothing is allocated, the type's Aborted runs when `spec` is set (not for an unknown type or a
// direction), and the sender gets one End(receiver, reason). The refusal is said through the tally when the game thread
// finishes it.
void BulkReceiver::Refuse_(Conn& c, const BulkBeginPayload& b, const StreamRef& ref, const TypeSpec* spec, Reason why,
                           Pending& pend) {
    OutboxEntry e;
    e.peer = c.peer;
    e.ref = ref;
    e.spec = spec;
    e.why = why;
    e.hasEnd = true;
    e.refusal = true;
    e.end = BulkEndPayload{b.id, kWhoseReceiver, static_cast<uint8_t>(why), 0};
    e.bytes = b.totalBytes;
    e.crc = b.crc32;
    PushOutbox_(c, std::move(e), pend);
}

// The Begin, in order. Anything past the id check consumes the id: the high-water has moved.
void BulkReceiver::BeginLocked_(Conn& c, const uint8_t* data, int len, Pending& pend) {
    if (len != static_cast<int>(sizeof(BulkBeginPayload))) {
        Malformed_(c, "begin length", pend);
        return;
    }
    BulkBeginPayload b;
    std::memcpy(&b, data, sizeof(b));
    StreamRef ref;
    ref.slot = c.peer.slot;
    ref.connection = c.peer.connection;
    ref.id = b.id;
    ref.type = b.type;
    ref.totalBytes = b.totalBytes;
    ref.rawBytes = b.rawBytes;
    std::memcpy(ref.meta, b.meta, kMetaBytes);

    // A host's Begin that fails the id check: the high-water moves forward when the id is ahead of it, never back, and
    // the host's handle is told malformed. Only an id AHEAD has such a handle: an id at or below the high-water names a
    // stream this side already answered or is still receiving, and a reply naming it would end that live stream at its
    // sender. That one is counted by Malformed_ and dropped.
    const auto hostBadId = [&] {
        if (EndsPeer_(c.peer) || b.id <= c.highWater) return;
        c.highWater = b.id;
        if (!HostFull_(c)) Refuse_(c, b, ref, nullptr, Reason::Malformed, pend);
    };

    // Reserved bits are judged before the id: a Begin that is not even well formed reaches no sink.
    if (b.reserved != 0 || (b.flags & ~kFlagDeflated) != 0) {
        Malformed_(c, "begin reserved bits", pend);
        hostBadId();
        return;
    }

    if (static_cast<uint64_t>(b.id) != c.highWater + 1) {
        char what[64];
        std::snprintf(what, sizeof(what), "begin id %u after %llu", b.id, static_cast<unsigned long long>(c.highWater));
        Malformed_(c, "begin id out of order", pend, what);
        hostBadId();
        return;
    }
    c.highWater = b.id;
    if (HostFull_(c)) return;

    // The four refusals below (unknown type, direction, bound, busy by a second stream of a type) are answered with the
    // typed End and no strike against a client: a client's own Send refuses each of them locally (bulk_send.cpp Send,
    // BeginAllowed_), so only a hostile one arrives, and the flood bucket (16 messages a second) bounds what it can
    // cost. MTA ends the connection at each (CLatentReceiver.cpp:126-129); a refusal the sender can act on is kept
    // because the typed answer is what the sender's handle resolves on.
    const TypeSpec* spec = types_.Find(b.type);
    if (!spec) return Refuse_(c, b, ref, nullptr, Reason::UnknownType, pend);

    // A direction the type never flows is no stream of it: no sink call (a Save sink on the host has nothing to abort),
    // only the typed End.
    const uint8_t direction = c.peer.fromClient ? kClientToHost : kHostToClient;
    if ((spec->directions & direction) == 0) return Refuse_(c, b, ref, nullptr, Reason::Direction, pend);

    const bool deflated = (b.flags & kFlagDeflated) != 0;
    const bool overMax = b.totalBytes > spec->maxBytes || b.rawBytes > spec->maxRawBytes;
    const bool boundBroken = (overMax && !reds_.boundOff) ||
                             (!deflated && b.rawBytes != b.totalBytes) || (deflated && !spec->allowDeflate) ||
                             (b.totalBytes == 0 && !spec->emptyAllowed);
    if (boundBroken) return Refuse_(c, b, ref, spec, Reason::Bound, pend);

    if (!spec->preWorld && !(hooks_.worldReady && hooks_.worldReady(c.peer)))
        return Refuse_(c, b, ref, spec, Reason::PreWorld, pend);

    // A worker that never started cannot validate anything: every stream would sit validating and hold its charge.
    const uint64_t charge = static_cast<uint64_t>(b.totalBytes) + (deflated ? b.rawBytes : 0u);
    if (worker_.Failed() || c.receiving[b.type] > 0 || c.charged + charge > c.budget)
        return Refuse_(c, b, ref, spec, Reason::Busy, pend);

    const Reason admit = spec->sink->AdmitBegin(ref);
    if (admit != kAdmitted) return Refuse_(c, b, ref, spec, admit, pend);

    // The whole stream's room is reserved now. A failed allocation is a busy refusal, never an exception on the net
    // thread; the sink admitted it, so its Aborted runs (Refuse_ names the spec).
    Bytes buf;
    try {
        if (b.totalBytes != 0) buf.reserve(b.totalBytes);
    } catch (const std::bad_alloc&) {
        return Refuse_(c, b, ref, spec, Reason::Busy, pend);
    }

    auto rec = std::make_unique<Record>();
    rec->peer = c.peer;
    rec->ref = ref;
    rec->spec = spec;
    rec->deflated = deflated;
    rec->totalBytes = b.totalBytes;
    rec->rawBytes = b.rawBytes;
    rec->crc = b.crc32;
    rec->gen = gen_;
    rec->charge = charge;
    rec->buf = std::move(buf);
    c.charged += charge;
    Record& r = *rec;
    records_[RecordKey(c.peer.connection, b.id)] = std::move(rec);
    if (b.totalBytes == 0) {
        // An accepted empty stream has no bytes to wait for: it goes straight to validation.
        r.state = State::Validating;
        SubmitJob_(r);
    } else {
        r.state = State::Receiving;
        ++c.receiving[b.type];
    }
}

void BulkReceiver::ChunkLocked_(Conn& c, const uint8_t* data, int len, Pending& pend) {
    if (len < static_cast<int>(sizeof(BulkChunkHeader))) {
        Malformed_(c, "chunk length", pend);
        return;
    }
    BulkChunkHeader h;
    std::memcpy(&h, data, sizeof(h));
    if (static_cast<uint64_t>(h.id) > c.highWater) {
        if (EndsPeer_(c.peer)) {
            Malformed_(c, "chunk above the high-water", pend);
        } else if (!c.aboveLogged) {
            c.aboveLogged = true;
            pend.said = Pending::Said::HostChunkAbove;
            pend.id = h.id;
            pend.highWater = c.highWater;
        }
        return;
    }
    auto it = records_.find(RecordKey(c.peer.connection, h.id));
    if (it == records_.end() || it->second->state != State::Receiving) {
        // A stream that is over (refused, ended, cancelled) whose sender has not heard yet: dropped, counted, and no
        // reply -- the sender's End is on its way. MTA fails the connection on an id that is not the active one
        // (CLatentReceiver.cpp:140-141); a typed refusal leaves chunks in flight behind its Begin, so here that is
        // normal and never fatal.
        ++staleTotal_;
        if (logStale_.load(std::memory_order_relaxed)) {
            pend.said = Pending::Said::Stale;
            pend.slot = c.peer.slot;
            pend.id = h.id;
            pend.count = staleTotal_;
        }
        return;
    }
    Record& r = *it->second;
    const uint32_t remaining = r.totalBytes - r.received;
    const uint32_t expect = remaining < kBulkChunkBytes ? remaining : kBulkChunkBytes;
    const uint32_t dataLen = static_cast<uint32_t>(len) - static_cast<uint32_t>(sizeof(h));
    if (h.index != r.nextIndex || dataLen != expect) {
        Malformed_(c, h.index != r.nextIndex ? "chunk index" : "chunk length", pend);
        if (!EndsPeer_(c.peer)) PushOutbox_(c, Detach_(r, Reason::Malformed, true), pend);
        return;
    }
    r.buf.insert(r.buf.end(), data + sizeof(h), data + len);
    r.received += dataLen;
    ++r.nextIndex;
    if (r.received == r.totalBytes) {
        r.state = State::Validating;
        --c.receiving[r.ref.type];
        SubmitJob_(r);
    }
}

void BulkReceiver::EndLocked_(Conn& c, const uint8_t* data, int len, Pending& pend) {
    if (len != static_cast<int>(sizeof(BulkEndPayload))) {
        Malformed_(c, "end length", pend);
        return;
    }
    BulkEndPayload e;
    std::memcpy(&e, data, sizeof(e));
    if (e.whose > kWhoseReceiver || e.reserved != 0 || e.reason > kReasonMax) {
        Malformed_(c, "end fields", pend);
        return;
    }
    if (e.whose == kWhoseReceiver) {
        // About one of OUR streams: the send side reads it, so its queue stays the game thread's alone. The inbox
        // is bounded per connection: past it a client is a flood, and a host's excess is dropped and counted.
        if (c.inboxed >= kInboxLimit) {
            if (c.peer.fromClient) {
                if (!c.violated) {
                    c.violated = true;
                    pend.violation = true;
                    pend.kind = Violation::Flood;
                    std::snprintf(pend.what, sizeof(pend.what), "bulk inbox");
                }
            } else if (++c.inboxDropped == 1) {
                pend.said = Pending::Said::InboxFull;
                pend.connection = c.peer.connection;
            }
            return;
        }
        ++c.inboxed;
        inbox_.push_back(Inbound{c.peer, e});
        dirty_.store(true, std::memory_order_release);
        return;
    }
    // The sender ends one of its own streams that this side is still receiving; anything else is ignored. MTA takes a
    // cancel for any other id as a receive error (CLatentReceiver.cpp:140-141); here the receiver may already have ended
    // that stream itself (a refusal, a world change) before the sender's abort arrived, so the late abort is no error.
    auto it = records_.find(RecordKey(c.peer.connection, e.id));
    if (it == records_.end() || it->second->state != State::Receiving) return;
    PushOutbox_(c, Detach_(*it->second, Reason::Abort, true), pend);
}

// Moves a record into `ended` (the one place it happens, under the lock) and returns what the game thread owes it.
BulkReceiver::OutboxEntry BulkReceiver::Detach_(Record& r, Reason why, bool sendEnd) {
    OutboxEntry e;
    e.peer = r.peer;
    e.ref = r.ref;
    e.spec = r.spec;
    e.why = why;
    e.hasEnd = sendEnd;
    e.end = BulkEndPayload{r.ref.id, kWhoseReceiver, static_cast<uint8_t>(why), 0};
    e.charge = r.charge;
    e.bytes = r.totalBytes;
    e.crc = r.crc;
    e.dead = std::move(r.buf);
    auto conn = conns_.find(r.peer.connection);
    if (r.state == State::Receiving && conn != conns_.end() && conn->second->receiving[r.ref.type] > 0)
        --conn->second->receiving[r.ref.type];
    r.state = State::Ended;
    records_.erase(RecordKey(r.peer.connection, r.ref.id));  // `r` is gone after this line
    return e;
}

// The stream's bytes are all here (or it is empty): the worker takes them. The record keeps its charge.
void BulkReceiver::SubmitJob_(Record& r) {
    ReceiveJob job;
    job.ref = r.ref;
    job.spec = r.spec;
    job.deflated = r.deflated;
    job.rawBytes = r.rawBytes;
    job.crc = r.crc;
    job.skipCrc = reds_.crcSkip;
    job.bytes = std::move(r.buf);
    const uint64_t key = RecordKey(r.peer.connection, r.ref.id);
    job.done = [this, key](ReceiveOutcome&& out) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            results_.push_back(Posted{key, std::move(out)});
        }
        dirty_.store(true, std::memory_order_release);
    };
    worker_.SubmitReceive(std::move(job));
}

// What a message owes the log and the session once the table lock is released.
void BulkReceiver::Say_(const Pending& pend) {
    switch (pend.said) {
    case Pending::Said::None: break;
    case Pending::Said::HostChunkAbove:
        BULK_LOGW(kHostChunkAboveLine, pend.id, static_cast<unsigned long long>(pend.highWater));
        break;
    case Pending::Said::Stale:
        BULK_LOGI(kStaleChunkLine, pend.slot, pend.id, pend.count);
        Events().lastStaleId.store(pend.id, std::memory_order_release);
        Events().staleChunks.fetch_add(1, std::memory_order_acq_rel);
        break;
    case Pending::Said::InboxFull: BULK_LOGW(kInboxFullLine, pend.connection); break;
    }
}

void BulkReceiver::Fire_(const Peer& peer, const Pending& pend) {
    Say_(pend);
    if (pend.violation && hooks_.violation) hooks_.violation(peer, pend.kind, pend.what);
}

void BulkReceiver::OnBegin(const Peer& peer, const uint8_t* data, int len, uint64_t nowMs) {
    Pending pend;
    {
        std::lock_guard<std::mutex> lk(mu_);
        Conn* c = ConnFor_(peer);
        if (!c || c->violated) return;
        if (!ChargeFlood_(*c, nowMs, true, static_cast<size_t>(len))) {
            c->violated = true;
            pend.violation = true;
            pend.kind = Violation::Flood;
            std::snprintf(pend.what, sizeof(pend.what), "bulk begin flood");
        } else {
            BeginLocked_(*c, data, len, pend);
        }
    }
    Fire_(peer, pend);
}

void BulkReceiver::OnChunk(const Peer& peer, const uint8_t* data, int len, uint64_t nowMs) {
    Pending pend;
    {
        std::lock_guard<std::mutex> lk(mu_);
        Conn* c = ConnFor_(peer);
        if (!c || c->violated) return;
        if (!ChargeFlood_(*c, nowMs, false, static_cast<size_t>(len))) {
            c->violated = true;
            pend.violation = true;
            pend.kind = Violation::Flood;
            std::snprintf(pend.what, sizeof(pend.what), "bulk chunk flood");
        } else {
            ChunkLocked_(*c, data, len, pend);
        }
    }
    Fire_(peer, pend);
}

void BulkReceiver::OnEnd(const Peer& peer, const uint8_t* data, int len, uint64_t nowMs) {
    Pending pend;
    {
        std::lock_guard<std::mutex> lk(mu_);
        Conn* c = ConnFor_(peer);
        if (!c || c->violated) return;
        if (!ChargeFlood_(*c, nowMs, true, static_cast<size_t>(len))) {
            c->violated = true;
            pend.violation = true;
            pend.kind = Violation::Flood;
            std::snprintf(pend.what, sizeof(pend.what), "bulk end flood");
        } else {
            EndLocked_(*c, data, len, pend);
        }
    }
    Fire_(peer, pend);
}

void BulkReceiver::OnDisconnect(uint32_t connection) {
    std::vector<OutboxEntry> closing;
    std::vector<ConnCounts> counts;
    int receiving = 0, validating = 0;
    bool had = false;
    {
        // One lock section: the outbox is taken and the connection erased together, so a refusal the net thread pushes
        // can never fall between them and be destroyed with the connection unanswered.
        std::lock_guard<std::mutex> lk(mu_);
        closedHandles_.insert(connection);
        auto ci = conns_.find(connection);
        if (ci != conns_.end()) {
            had = true;
            TakeOutbox_(*ci->second, closing, counts);
        }
        std::vector<uint64_t> keys;
        for (auto& kv : records_)
            if (kv.second->peer.connection == connection) keys.push_back(kv.first);
        for (const uint64_t key : keys) {
            Record& r = *records_[key];
            if (r.state == State::Receiving) {
                ++receiving;
                closing.push_back(Detach_(r, Reason::Leaving, false));
            } else if (r.state == State::Validating) {
                ++validating;
                r.state = State::Ending;
            }
        }
        conns_.erase(connection);
        for (auto it = inbox_.begin(); it != inbox_.end();) {
            if (it->peer.connection == connection) it = inbox_.erase(it);
            else ++it;
        }
    }
    SayCounts_(counts);
    for (OutboxEntry& e : closing) Finish_(e, nullptr);
    if (had || receiving + validating > 0) BULK_LOGI(kConnDroppedLine, connection, receiving, validating);
}

void BulkReceiver::NoteWorldChange() {
    std::vector<OutboxEntry> closing;
    {
        std::lock_guard<std::mutex> lk(mu_);
        ++gen_;
        std::vector<uint64_t> keys;
        for (auto& kv : records_)
            if (kv.second->state == State::Receiving && !kv.second->spec->preWorld) keys.push_back(kv.first);
        for (const uint64_t key : keys) closing.push_back(Detach_(*records_[key], Reason::World, true));
    }
    for (OutboxEntry& e : closing) Finish_(e, nullptr);
}

void BulkReceiver::EndAll() {
    DrainOutbox_(0);
    std::vector<OutboxEntry> closing;
    std::vector<Result> finished;
    {
        std::lock_guard<std::mutex> lk(mu_);
        std::unordered_map<uint64_t, Result> done;
        for (Posted& p : results_) done[p.key] = std::move(p.outcome.result);
        results_.clear();
        std::vector<uint64_t> keys;
        for (auto& kv : records_) keys.push_back(kv.first);
        for (const uint64_t key : keys) {
            auto d = done.find(key);
            finished.push_back(d != done.end() ? std::move(d->second) : Result{});
            closing.push_back(Detach_(*records_[key], Reason::Leaving, false));
        }
        conns_.clear();
        closedHandles_.clear();
        inbox_.clear();
    }
    for (size_t i = 0; i < closing.size(); ++i) Finish_(closing[i], finished[i].data ? &finished[i] : nullptr);
}

bool BulkReceiver::Progress(TypeId type, uint64_t& received, uint64_t& total) const {
    std::lock_guard<std::mutex> lk(mu_);
    bool any = false;
    received = 0;
    total = 0;
    for (const auto& kv : records_) {
        const Record& r = *kv.second;
        if (r.ref.type != type || (r.state != State::Receiving && r.state != State::Validating)) continue;
        any = true;
        received += r.received;
        total += r.totalBytes;
    }
    return any;
}

void SetCurrentReceiver(BulkReceiver* receiver) {
    std::lock_guard<std::mutex> lk(g_currentMu);
    g_current = receiver;
}

bool ReceiveProgress(TypeId type, uint64_t& received, uint64_t& total) {
    std::lock_guard<std::mutex> lk(g_currentMu);
    if (g_current) return g_current->Progress(type, received, total);
    received = 0;
    total = 0;
    return false;
}

BulkReceiver::Counts BulkReceiver::Count() const {
    std::lock_guard<std::mutex> lk(mu_);
    Counts n;
    for (const auto& kv : records_) {
        switch (kv.second->state) {
        case State::Receiving:  ++n.receiving; break;
        case State::Validating: ++n.validating; break;
        case State::Ending:     ++n.ending; break;
        case State::Ended:      break;
        }
    }
    for (const auto& kv : conns_) n.outbox += kv.second->outbox.size();
    n.inbox = inbox_.size();
    n.results = results_.size();
    n.stale = staleTotal_;
    return n;
}

}  // namespace coop::net::bulk

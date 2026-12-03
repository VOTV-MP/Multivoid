// coop/net/bulk/bulk_receive.cpp -- see coop/net/bulk/bulk_receive.h.

#include "coop/net/bulk/bulk_receive.h"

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

constexpr uint64_t Key(uint32_t connection, uint32_t id) { return (static_cast<uint64_t>(connection) << 32) | id; }

// The log lines the bulk drill reads, each one text in one place.
constexpr char kHostMalformedLine[] = "bulk: host stream %u malformed (%s) -- ended, staying";
constexpr char kHostChunkAboveLine[] = "bulk: host chunk for stream %u above the high-water %llu -- dropped, staying";
constexpr char kStaleChunkLine[] = "bulk: stale chunk from slot %d id %u (count %u)";
constexpr char kStreamAppliedLine[] = "bulk: stream %u type %u slot %d applied (%u B, crc 0x%08X)";
constexpr char kStreamEndedLine[] = "bulk: stream %u type %u slot %d ended: %s (%u B)";
constexpr char kOutboxFullLine[] = "bulk: connection %u outbox full: %u Ends dropped";
constexpr char kInboxFullLine[] = "bulk: connection %u inbox full: the host's Ends are dropped";
constexpr char kConnDroppedLine[] = "bulk: connection %u dropped: %d receiving ended, %d validating marked";

// The receiver the session runs, for a reader on any thread (the join screen's progress). The mutex is what makes the
// answer safe: SetCurrentReceiver(nullptr) returns only after no reader is inside the receiver.
std::mutex g_currentMu;
BulkReceiver* g_current = nullptr;

}  // namespace

// What a message decided, acted on after the table lock is released: a violation of its sender, and the one log line
// the message owes (nothing is logged under the lock).
struct BulkReceiver::Pending {
    enum class Said : uint8_t { None, HostMalformed, HostChunkAbove, Stale, InboxFull };
    bool      violation = false;
    Violation kind = Violation::Malformed;
    char      what[64] = {};
    Said      said = Said::None;
    uint32_t  id = 0;
    uint32_t  count = 0;
    uint64_t  highWater = 0;
    uint32_t  connection = 0;
    int       slot = 0;
};

// A stream's ending, decided under the lock and carried out on the game thread: the sink's Aborted (when `spec` is
// set), the End the sender is owed (when `hasEnd`), and the charge released once the sink call returned. `endOnly` is
// an End the sender's queue refused, parked until the queue has room: nothing else of the stream is left to do.
struct BulkReceiver::OutboxEntry {
    Peer            peer;
    StreamRef       ref;
    const TypeSpec* spec = nullptr;
    Reason          why = Reason::Malformed;
    bool            hasEnd = false;
    bool            refusal = false;  // refused at the Begin: said through the refusal tally, not a line each
    bool            endOnly = false;
    BulkEndPayload  end{};
    uint64_t        charge = 0;
    uint32_t        bytes = 0;
    uint32_t        crc = 0;
    Bytes           dead;  // a half-received buffer: a big one is freed by the worker, never on the net or game thread
};

struct BulkReceiver::Record {
    Peer            peer;
    StreamRef       ref;
    const TypeSpec* spec = nullptr;
    State           state = State::Receiving;
    bool            deflated = false;
    uint32_t        totalBytes = 0;
    uint32_t        rawBytes = 0;
    uint32_t        crc = 0;
    uint32_t        received = 0;
    uint32_t        nextIndex = 0;
    uint32_t        gen = 0;
    uint64_t        charge = 0;
    Bytes           buf;
};

struct BulkReceiver::Conn {
    Peer                      peer;
    uint64_t                  highWater = 0;
    uint64_t                  charged = 0;
    uint64_t                  budget = 0;
    uint16_t                  receiving[kMaxTypes] = {};
    IntentBucket              messages;
    IntentBucket              bytes;
    bool                      violated = false;
    bool                      aboveLogged = false;
    uint32_t                  endsDropped = 0;
    uint32_t                  inboxed = 0;       // whose=1 Ends of this connection waiting in inbox_
    uint32_t                  inboxDropped = 0;  // the host's Ends dropped past kInboxLimit
    std::deque<OutboxEntry>   outbox;
};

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
// ends nothing here: the caller ends the record it names, the line says the client stays.
// MTA: CLatentReceiver::OnReceiveError (CLatentReceiver.cpp:48-56) disconnects on every receive error, whoever sent
// it; here a host's bad stream ends only its own record, because the host may cheat and we relay.
void BulkReceiver::Malformed_(Conn& c, uint32_t id, const char* what, Pending& pend) {
    if (EndsPeer_(c.peer)) {
        if (c.violated) return;
        c.violated = true;
        pend.violation = true;
        pend.kind = Violation::Malformed;
        std::snprintf(pend.what, sizeof(pend.what), "%s", what);
        return;
    }
    pend.said = Pending::Said::HostMalformed;
    pend.id = id;
    std::snprintf(pend.what, sizeof(pend.what), "%s", what);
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
            // clock ends the wait (MTA has no reply, so it has no reply to lose). Only a host that sends past 64
            // Begins faster than the game thread answers them reaches this, so it wedges its own sends to us.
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

// A Begin refused: nothing is allocated, the type's Aborted runs when the type is registered, and the sender gets
// one End(receiver, reason). The refusal is said through the tally when the game thread finishes it.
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
        Malformed_(c, 0, "begin length", pend);
        return;
    }
    BulkBeginPayload b;
    std::memcpy(&b, data, sizeof(b));
    StreamRef ref;
    ref.slot = c.peer.slot;
    ref.connection = c.peer.connection;
    ref.id = b.id;
    ref.type = b.type;
    std::memcpy(ref.meta, b.meta, kMetaBytes);

    // A host's Begin that fails the id check: the high-water moves forward when the id is ahead of it, never back, and
    // the host's handle is told malformed. Only an id AHEAD has such a handle: an id at or below the high-water names a
    // stream this side already answered or is still receiving, and a reply naming it would end that live stream at its
    // sender. That one is logged by Malformed_ and dropped.
    const auto hostBadId = [&] {
        if (EndsPeer_(c.peer) || b.id <= c.highWater) return;
        c.highWater = b.id;
        Refuse_(c, b, ref, nullptr, Reason::Malformed, pend);
    };

    // Reserved bits are judged before the id: a Begin that is not even well formed reaches no sink.
    if (b.reserved != 0 || (b.flags & ~kFlagDeflated) != 0) {
        Malformed_(c, b.id, "begin reserved bits", pend);
        hostBadId();
        return;
    }

    if (static_cast<uint64_t>(b.id) != c.highWater + 1) {
        char what[64];
        std::snprintf(what, sizeof(what), "begin id %u after %llu", b.id, static_cast<unsigned long long>(c.highWater));
        Malformed_(c, b.id, what, pend);
        hostBadId();
        return;
    }
    c.highWater = b.id;

    // The four refusals below (unknown type, direction, bound, busy by a second stream of a type) are answered with the
    // typed End and no strike against a client: a client's own Send refuses each of them locally (bulk_send.cpp Send,
    // BeginAllowed_), so only a hostile one arrives, and the flood bucket (16 messages a second) bounds what it can
    // cost. MTA ends the connection at each (CLatentReceiver.cpp:126-129); a refusal the sender can act on is kept
    // because the typed answer is what the sender's handle resolves on.
    const TypeSpec* spec = types_.Find(b.type);
    if (!spec) return Refuse_(c, b, ref, nullptr, Reason::UnknownType, pend);

    const uint8_t direction = c.peer.fromClient ? kClientToHost : kHostToClient;
    if ((spec->directions & direction) == 0) return Refuse_(c, b, ref, spec, Reason::Direction, pend);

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
    records_[Key(c.peer.connection, b.id)] = std::move(rec);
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
        Malformed_(c, 0, "chunk length", pend);
        return;
    }
    BulkChunkHeader h;
    std::memcpy(&h, data, sizeof(h));
    if (static_cast<uint64_t>(h.id) > c.highWater) {
        if (EndsPeer_(c.peer)) {
            Malformed_(c, h.id, "chunk above the high-water", pend);
        } else if (!c.aboveLogged) {
            c.aboveLogged = true;
            pend.said = Pending::Said::HostChunkAbove;
            pend.id = h.id;
            pend.highWater = c.highWater;
        }
        return;
    }
    auto it = records_.find(Key(c.peer.connection, h.id));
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
        Malformed_(c, h.id, h.index != r.nextIndex ? "chunk index" : "chunk length", pend);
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
        Malformed_(c, 0, "end length", pend);
        return;
    }
    BulkEndPayload e;
    std::memcpy(&e, data, sizeof(e));
    if (e.whose > kWhoseReceiver || e.reserved != 0 || e.reason > kReasonMax) {
        Malformed_(c, e.id, "end fields", pend);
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
    auto it = records_.find(Key(c.peer.connection, e.id));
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
    records_.erase(Key(r.peer.connection, r.ref.id));  // `r` is gone after this line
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
    const uint64_t key = Key(r.peer.connection, r.ref.id);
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
    case Pending::Said::HostMalformed:
        BULK_LOGW(kHostMalformedLine, pend.id, pend.what);
        Events().hostStayed.fetch_add(1, std::memory_order_acq_rel);
        break;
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

void BulkReceiver::ReleaseCharge_(uint32_t connection, uint64_t charge) {
    if (charge == 0) return;
    std::lock_guard<std::mutex> lk(mu_);
    auto it = conns_.find(connection);
    if (it == conns_.end()) return;
    Conn& c = *it->second;
    c.charged = c.charged > charge ? c.charged - charge : 0;
}

// An End the sender's queue refused goes back to the front of its connection's outbox as an End and nothing else, so
// the next tick offers it again and no End is lost on this path.
void BulkReceiver::Park_(const OutboxEntry& e) {
    OutboxEntry parked;
    parked.peer = e.peer;
    parked.why = e.why;
    parked.hasEnd = true;
    parked.endOnly = true;
    parked.end = e.end;
    std::lock_guard<std::mutex> lk(mu_);
    auto it = conns_.find(e.peer.connection);
    if (it == conns_.end()) return;
    it->second->outbox.push_front(std::move(parked));
    dirty_.store(true, std::memory_order_release);
}

// The game-thread half of a stream's ending: the sink's Aborted, the stream's one log line (a refusal goes through the
// tally's rate instead), the charge released once the sink call has returned, and the End the sender is owed.
void BulkReceiver::Finish_(OutboxEntry& e, Result* finished) {
    if (!e.endOnly) {
        // A customer's fault in its own Aborted ends no one else's stream: this one still releases its charge and sends
        // its End, and the rest of the drain (the session's teardown among it) still runs.
        if (e.spec) {
            try {
                e.spec->sink->Aborted(e.ref, e.why, finished);
            } catch (...) {
                BULK_LOGE("bulk: stream %u type %u -- the sink's Aborted threw; the stream ends anyway", e.ref.id,
                          static_cast<unsigned>(e.ref.type));
            }
        }
        if (e.refusal)
            tally_.Note(static_cast<std::uint8_t>(e.ref.slot < 0 ? 255 : e.ref.slot), ReasonName(e.why),
                        RefusalTally::Clock::now());
        else if (e.why == Reason::Applied)
            BULK_LOGI(kStreamAppliedLine, e.ref.id, static_cast<unsigned>(e.ref.type), e.ref.slot, e.bytes, e.crc);
        else
            BULK_LOGI(kStreamEndedLine, e.ref.id, static_cast<unsigned>(e.ref.type), e.ref.slot, ReasonName(e.why),
                    e.bytes);
        ReleaseCharge_(e.peer.connection, e.charge);
        worker_.Discard(std::move(e.dead));
    }
    if (e.hasEnd && hooks_.queueEnd && !hooks_.queueEnd(e.peer, e.end)) Park_(e);
}

// Under the lock: the connection's outbox, in order, onto `take`; its dropped-End count onto `dropped` for the caller to
// say once the lock is released.
void BulkReceiver::TakeOutbox_(Conn& c, std::vector<OutboxEntry>& take,
                               std::vector<std::pair<uint32_t, uint32_t>>& dropped) {
    if (c.endsDropped != 0) {
        dropped.emplace_back(c.peer.connection, c.endsDropped);
        c.endsDropped = 0;
    }
    for (OutboxEntry& e : c.outbox) take.push_back(std::move(e));
    c.outbox.clear();
}

void BulkReceiver::DrainOutbox_(uint32_t onlyConnection) {
    std::vector<OutboxEntry> take;
    std::vector<std::pair<uint32_t, uint32_t>> dropped;
    {
        std::lock_guard<std::mutex> lk(mu_);
        for (auto& kv : conns_) {
            if (onlyConnection != 0 && kv.second->peer.connection != onlyConnection) continue;
            TakeOutbox_(*kv.second, take, dropped);
        }
    }
    for (const auto& d : dropped) BULK_LOGW(kOutboxFullLine, d.first, d.second);
    for (OutboxEntry& e : take) Finish_(e, nullptr);
}

// The worker's results, each to its record: a stream whose connection is gone ends Aborted(leaving); a failed one
// ends with its own reason; a non-preWorld one from before a world change ends Aborted(world); else Apply, then the
// End. A false Apply is a failed step the sink cleaned up itself: sink-refused, and no Aborted after it.
void BulkReceiver::DrainResults_() {
    std::deque<Posted> take;
    {
        std::lock_guard<std::mutex> lk(mu_);
        take.swap(results_);
    }
    for (Posted& p : take) {
        OutboxEntry e;
        bool apply = false;
        {
            std::lock_guard<std::mutex> lk(mu_);
            auto it = records_.find(p.key);
            if (it == records_.end()) continue;
            Record& r = *it->second;
            if (r.state == State::Ending) {
                e = Detach_(r, Reason::Leaving, false);
            } else if (r.state == State::Validating) {
                if (p.outcome.reason != Reason::Applied) e = Detach_(r, p.outcome.reason, true);
                else if (!r.spec->preWorld && r.gen != gen_) e = Detach_(r, Reason::World, true);
                else {
                    e = Detach_(r, Reason::Applied, true);
                    apply = true;
                }
            } else {
                continue;
            }
        }
        if (apply) {
            const TypeSpec* spec = e.spec;
            e.spec = nullptr;  // Aborted does not run after an Apply, whichever way it went
            if (!spec->sink->Apply(e.ref, p.outcome.result)) {
                e.why = Reason::SinkRefused;
                e.end.reason = static_cast<uint8_t>(Reason::SinkRefused);
            }
            Finish_(e, nullptr);
        } else {
            Finish_(e, &p.outcome.result);
        }
    }
}

void BulkReceiver::DrainInbox_() {
    std::deque<Inbound> take;
    {
        std::lock_guard<std::mutex> lk(mu_);
        take.swap(inbox_);
        for (auto& kv : conns_) kv.second->inboxed = 0;
    }
    if (!hooks_.inboundEnd) return;
    for (const Inbound& in : take) hooks_.inboundEnd(in.peer, in.end);
}

void BulkReceiver::Tick() {
    if (dirty_.exchange(false, std::memory_order_acq_rel)) {
        DrainOutbox_(0);
        DrainResults_();
        DrainInbox_();
    }
    tally_.Flush(RefusalTally::Clock::now());
}

void BulkReceiver::OnDisconnect(uint32_t connection) {
    std::vector<OutboxEntry> closing;
    std::vector<std::pair<uint32_t, uint32_t>> dropped;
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
            TakeOutbox_(*ci->second, closing, dropped);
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
    for (const auto& d : dropped) BULK_LOGW(kOutboxFullLine, d.first, d.second);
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

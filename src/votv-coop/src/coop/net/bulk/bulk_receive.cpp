// coop/net/bulk/bulk_receive.cpp -- see coop/net/bulk/bulk_receive.h.

#include "coop/net/bulk/bulk_receive.h"

#include "ue_wrap/core/log.h"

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

}  // namespace

// What a message decided about its sender, acted on after the table lock is released.
struct BulkReceiver::Pending {
    bool      violation = false;
    Violation kind = Violation::Malformed;
    char      what[64] = {};
};

// A stream's ending, decided under the lock and carried out on the game thread: the sink's Aborted (when `spec` is
// set), the End the sender is owed (when `hasEnd`), and the charge released once the sink call returned.
struct BulkReceiver::OutboxEntry {
    Peer            peer;
    StreamRef       ref;
    const TypeSpec* spec = nullptr;
    Reason          why = Reason::Malformed;
    bool            hasEnd = false;
    BulkEndPayload  end{};
    uint64_t        charge = 0;
    uint32_t        bytes = 0;
    uint32_t        crc = 0;
    Bytes           dead;  // a half-received buffer: freed with the entry on the game thread, not on the net thread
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

BulkReceiver::~BulkReceiver() = default;

void BulkReceiver::SetHooks(Hooks hooks) { hooks_ = std::move(hooks); }

BulkReceiver::Conn& BulkReceiver::ConnFor_(const Peer& peer) {
    std::unique_ptr<Conn>& slot = conns_[peer.connection];
    if (!slot) {
        slot = std::make_unique<Conn>();
        slot->peer = peer;
        slot->budget = (peer.fromClient ? kClientBudgetBytes : kHostBudgetBytes) + (devBudget_ ? kDevBudgetBytes : 0);
    }
    return *slot;
}

// Both of a client's buckets are charged for every message, open or dropped (a Chunk spends bytes only): a client
// past them is a flood. A host's connection is not bucketed.
bool BulkReceiver::ChargeFlood_(Conn& c, uint64_t nowMs, bool message, size_t len) {
    if (!c.peer.fromClient) return true;
    const bool messageOk = !message || c.messages.Take(kMessageBudget, nowMs);
    const bool bytesOk = c.bytes.TakeN(kByteBudget, nowMs, static_cast<float>(len));
    return messageOk && bytesOk;
}

// A message that breaks a rule an honest sender never breaks. From a client it is a violation (bounds apply to
// clients only): the session ends the client, and the streams it held end with its connection. From the host it
// ends nothing here: the caller ends the record it names, the line says the client stays.
void BulkReceiver::Malformed_(Conn& c, uint32_t id, const char* what, Pending& pend) {
    if (c.peer.fromClient) {
        if (c.violated) return;
        c.violated = true;
        pend.violation = true;
        pend.kind = Violation::Malformed;
        std::snprintf(pend.what, sizeof(pend.what), "%s", what);
        return;
    }
    UE_LOGW(kHostMalformedLine, id, what);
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
            // The oldest End is dropped and counted; an Aborted is never dropped, only its End.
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
}

// A Begin refused: nothing is allocated, the type's Aborted runs when the type is registered, and the sender gets
// one End(receiver, reason).
void BulkReceiver::Refuse_(Conn& c, const BulkBeginPayload& b, const StreamRef& ref, const TypeSpec* spec, Reason why,
                           Pending& pend) {
    tally_.Note(static_cast<std::uint8_t>(c.peer.slot < 0 ? 255 : c.peer.slot), ReasonName(why),
                RefusalTally::Clock::now());
    OutboxEntry e;
    e.peer = c.peer;
    e.ref = ref;
    e.spec = spec;
    e.why = why;
    e.hasEnd = true;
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

    // Reserved bits are judged before the id: a Begin that is not even well formed moves nothing and reaches no sink.
    if (b.reserved != 0 || (b.flags & ~kFlagDeflated) != 0) {
        Malformed_(c, b.id, "begin reserved bits", pend);
        if (!c.peer.fromClient) Refuse_(c, b, ref, nullptr, Reason::Malformed, pend);
        return;
    }

    if (static_cast<uint64_t>(b.id) != c.highWater + 1) {
        // A replay or a skip. A client is ended; a host's Begin is refused (so its handle resolves) and the high-water
        // moves forward when the id is ahead of it, never back.
        char what[64];
        std::snprintf(what, sizeof(what), "begin id %u after %llu", b.id, static_cast<unsigned long long>(c.highWater));
        Malformed_(c, b.id, what, pend);
        if (!c.peer.fromClient) {
            if (b.id > c.highWater) c.highWater = b.id;
            Refuse_(c, b, ref, nullptr, Reason::Malformed, pend);
        }
        return;
    }
    c.highWater = b.id;

    const TypeSpec* spec = types_.Find(b.type);
    if (!spec) return Refuse_(c, b, ref, nullptr, Reason::UnknownType, pend);

    const uint8_t direction = c.peer.fromClient ? kClientToHost : kHostToClient;
    if ((spec->directions & direction) == 0) return Refuse_(c, b, ref, spec, Reason::Direction, pend);

    const bool deflated = (b.flags & kFlagDeflated) != 0;
    const bool boundBroken = b.totalBytes > spec->maxBytes || b.rawBytes > spec->maxRawBytes ||
                             (!deflated && b.rawBytes != b.totalBytes) || (deflated && !spec->allowDeflate) ||
                             (b.totalBytes == 0 && !spec->emptyAllowed);
    if (boundBroken) return Refuse_(c, b, ref, spec, Reason::Bound, pend);

    if (!spec->preWorld && !(hooks_.worldReady && hooks_.worldReady(c.peer)))
        return Refuse_(c, b, ref, spec, Reason::PreWorld, pend);

    const uint64_t charge = static_cast<uint64_t>(b.totalBytes) + (deflated ? b.rawBytes : 0u);
    if (c.receiving[b.type] > 0 || c.charged + charge > c.budget) return Refuse_(c, b, ref, spec, Reason::Busy, pend);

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
        if (c.peer.fromClient) {
            Malformed_(c, h.id, "chunk above the high-water", pend);
        } else if (!c.aboveLogged) {
            c.aboveLogged = true;
            UE_LOGW(kHostChunkAboveLine, h.id,
                    static_cast<unsigned long long>(c.highWater));
        }
        return;
    }
    auto it = records_.find(Key(c.peer.connection, h.id));
    if (it == records_.end() || it->second->state != State::Receiving) {
        // A stream that is over (refused, ended, cancelled) whose sender has not heard yet: dropped, counted, and no
        // reply -- the sender's End is on its way.
        ++staleTotal_;
        if (logStale_)
            UE_LOGI(kStaleChunkLine, c.peer.slot, h.id, staleTotal_);
        return;
    }
    Record& r = *it->second;
    const uint32_t remaining = r.totalBytes - r.received;
    const uint32_t expect = remaining < kBulkChunkBytes ? remaining : kBulkChunkBytes;
    const uint32_t dataLen = static_cast<uint32_t>(len) - static_cast<uint32_t>(sizeof(h));
    if (h.index != r.nextIndex || dataLen != expect) {
        Malformed_(c, h.id, h.index != r.nextIndex ? "chunk index" : "chunk length", pend);
        if (!c.peer.fromClient) PushOutbox_(c, Detach_(r, Reason::Malformed, true), pend);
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
                UE_LOGW(kInboxFullLine, c.peer.connection);
            }
            return;
        }
        ++c.inboxed;
        inbox_.push_back(Inbound{c.peer, e});
        return;
    }
    // The sender ends one of its own streams that this side is still receiving; anything else is ignored.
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
    job.bytes = std::move(r.buf);
    const uint64_t key = Key(r.peer.connection, r.ref.id);
    job.done = [this, key](ReceiveOutcome&& out) {
        std::lock_guard<std::mutex> lk(mu_);
        results_.push_back(Posted{key, std::move(out)});
    };
    worker_.SubmitReceive(std::move(job));
}

void BulkReceiver::Fire_(const Peer& peer, const Pending& pend) {
    if (pend.violation && hooks_.violation) hooks_.violation(peer, pend.kind, pend.what);
}

void BulkReceiver::OnBegin(const Peer& peer, const uint8_t* data, int len, uint64_t nowMs) {
    Pending pend;
    {
        std::lock_guard<std::mutex> lk(mu_);
        Conn& c = ConnFor_(peer);
        if (c.violated) return;
        if (!ChargeFlood_(c, nowMs, true, static_cast<size_t>(len))) {
            c.violated = true;
            pend.violation = true;
            pend.kind = Violation::Flood;
            std::snprintf(pend.what, sizeof(pend.what), "bulk begin flood");
        } else {
            BeginLocked_(c, data, len, pend);
        }
    }
    Fire_(peer, pend);
}

void BulkReceiver::OnChunk(const Peer& peer, const uint8_t* data, int len, uint64_t nowMs) {
    Pending pend;
    {
        std::lock_guard<std::mutex> lk(mu_);
        Conn& c = ConnFor_(peer);
        if (c.violated) return;
        if (!ChargeFlood_(c, nowMs, false, static_cast<size_t>(len))) {
            c.violated = true;
            pend.violation = true;
            pend.kind = Violation::Flood;
            std::snprintf(pend.what, sizeof(pend.what), "bulk chunk flood");
        } else {
            ChunkLocked_(c, data, len, pend);
        }
    }
    Fire_(peer, pend);
}

void BulkReceiver::OnEnd(const Peer& peer, const uint8_t* data, int len, uint64_t nowMs) {
    Pending pend;
    {
        std::lock_guard<std::mutex> lk(mu_);
        Conn& c = ConnFor_(peer);
        if (c.violated) return;
        if (!ChargeFlood_(c, nowMs, true, static_cast<size_t>(len))) {
            c.violated = true;
            pend.violation = true;
            pend.kind = Violation::Flood;
            std::snprintf(pend.what, sizeof(pend.what), "bulk end flood");
        } else {
            EndLocked_(c, data, len, pend);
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

// The game-thread half of a stream's ending: the sink's Aborted, the End the sender is owed, the stream's one log
// line, and the charge released once the sink call has returned.
void BulkReceiver::Finish_(OutboxEntry& e, Result* finished) {
    if (e.spec) e.spec->sink->Aborted(e.ref, e.why, finished);
    if (e.hasEnd && hooks_.queueEnd) hooks_.queueEnd(e.peer, e.end);
    if (e.why == Reason::Applied)
        UE_LOGI(kStreamAppliedLine, e.ref.id,
                static_cast<unsigned>(e.ref.type), e.ref.slot, e.bytes, e.crc);
    else
        UE_LOGI(kStreamEndedLine, e.ref.id, static_cast<unsigned>(e.ref.type),
                e.ref.slot, ReasonName(e.why), e.bytes);
    ReleaseCharge_(e.peer.connection, e.charge);
}

void BulkReceiver::DrainOutbox_(uint32_t onlyConnection) {
    std::vector<OutboxEntry> take;
    {
        std::lock_guard<std::mutex> lk(mu_);
        for (auto& kv : conns_) {
            Conn& c = *kv.second;
            if (onlyConnection != 0 && c.peer.connection != onlyConnection) continue;
            if (c.endsDropped != 0) {
                UE_LOGW(kOutboxFullLine, c.peer.connection, c.endsDropped);
                c.endsDropped = 0;
            }
            for (OutboxEntry& e : c.outbox) take.push_back(std::move(e));
            c.outbox.clear();
        }
    }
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
    DrainOutbox_(0);
    DrainResults_();
    DrainInbox_();
    std::lock_guard<std::mutex> lk(mu_);
    tally_.Flush(RefusalTally::Clock::now());
}

void BulkReceiver::OnDisconnect(uint32_t connection) {
    DrainOutbox_(connection);
    std::vector<OutboxEntry> closing;
    int receiving = 0, validating = 0;
    {
        std::lock_guard<std::mutex> lk(mu_);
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
    for (OutboxEntry& e : closing) Finish_(e, nullptr);
    UE_LOGI(kConnDroppedLine, connection, receiving, validating);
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

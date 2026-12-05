// coop/net/bulk/bulk_receive.h -- the receiving half of the bulk transfer: the table of streams being received and
// the one End the receiver owes the sender per stream.
//
// OnBegin, OnChunk and OnEnd run on the NET thread, from the session's receive divert. Tick, OnDisconnect,
// NoteWorldChange and EndAll run on the GAME thread: only there do a sink's Apply and Aborted run. One mutex
// guards the table; no CRC, inflate or large free runs under it (the worker does those, bulk_worker.h).
//
// A stream is a RECORD keyed by (arrival connection handle, id): receiving, validating, ended (`ending` while
// validating with its connection gone). Only the move into `ended` runs Apply or Aborted, so each stream gets
// exactly one. What the net thread decides goes into the connection's OUTBOX, drained on the game thread.
// Per connection: the high-water id (the next Begin is exactly one above), a byte budget, a count per type; a
// CLIENT's connection also has flood buckets and an outbox bound, and a rule it breaks is reported through the
// violation callback. A HOST's bad stream is ended and counted (said through a tally); the client stays.

#pragma once

#include "coop/net/bulk/bulk_dev.h"
#include "coop/net/bulk/bulk_log.h"
#include "coop/net/bulk/bulk_types.h"
#include "coop/net/bulk/bulk_worker.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/refusal_tally.h"

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace coop::net::bulk {

// MTA: CLatentReceiver.cpp:48-56 (a receive error ends the connection), :123-141 (the head and id checks). Divergences,
// each with its reason at the code: a typed refusal at the Begin instead of ending the connection (the sender learns why,
// and chunks already in flight behind a refused Begin are dropped, not fatal); one stream per type, not per peer (a
// picture must not wait behind the world save); a byte budget per connection; a host's bad stream never ends the client.
class BulkReceiver {
public:
    // A client connection on the host: 16 MiB (a Picture at its type's bound charges 4 MiB: it never deflates). The
    // host's connection on a client: 136 MiB (a 128 MiB Save and 8 MiB for Pictures). The Dev types add 64 MiB to either, only while their
    // row is set (SetDevBudget).
    static constexpr uint64_t kClientBudgetBytes = 16ull << 20;
    static constexpr uint64_t kHostBudgetBytes = 136ull << 20;
    static constexpr uint64_t kDevBudgetBytes = 64ull << 20;
    // The outbox of one connection: past it, a client is a flood; a host's further Begins are dropped and counted (and
    // the oldest End of a stream ending, past it).
    static constexpr size_t kOutboxLimit = 64;
    // The same bound on the Ends about our own streams waiting for the game thread's tick (whose=1).
    static constexpr size_t kInboxLimit = 64;

    struct Hooks {
        ViolationFn violation;  // a client peer broke a rule; the session ends it. Net or game thread.
        // Whether the receiver's world is up for this peer (a non-preWorld type is refused before it). Net thread, under
        // the table lock: it must be cheap and must not call back into bulk.
        std::function<bool(const Peer&)> worldReady;
        // An End the receiver owes the sender of a stream: the send side's queue takes it. False: the queue is full, and
        // the End stays in the connection's outbox for the next tick (never dropped here). Game thread.
        std::function<bool(const Peer&, const BulkEndPayload&)> queueEnd;
        // An End (whose = receiver) the other side sent about one of OUR streams, handed to the send side. Game thread.
        std::function<void(const Peer&, const BulkEndPayload&)> inboundEnd;
    };

    BulkReceiver(const TypeRegistry& types, BulkWorker& worker);
    ~BulkReceiver();
    BulkReceiver(const BulkReceiver&) = delete;
    BulkReceiver& operator=(const BulkReceiver&) = delete;

    // Before the first message; not changed while the session runs.
    void SetHooks(Hooks hooks);
    // Dev rows (the drill's): the Dev types' extra budget on every connection made afterwards; and a log line per
    // stale chunk (a chunk of a stream that is over), which the boundary legs of the drill read.
    void SetDevBudget(bool on) { devBudget_.store(on, std::memory_order_relaxed); }
    void SetLogStale(bool on) { logStale_.store(on, std::memory_order_relaxed); }
    // The drill's red arms, before the first message (bulk_dev.h).
    void SetReds(const DevReds& reds) { reds_ = reds; }

    // ---- net thread ----
    // `data`/`len` is the message payload as the session delivers it. `nowMs`: a steady clock's milliseconds.
    void OnBegin(const Peer& peer, const uint8_t* data, int len, uint64_t nowMs);
    void OnChunk(const Peer& peer, const uint8_t* data, int len, uint64_t nowMs);
    void OnEnd(const Peer& peer, const uint8_t* data, int len, uint64_t nowMs);

    // ---- game thread ----
    // Each tick: the outbox (Aborted calls, Ends onto the send queue), the worker's results (Apply or Aborted, then
    // the End), the Ends the other side sent about our streams, and the refusal tally's window.
    void Tick();
    // Nothing owes the game thread a drain (no outbox entry, worker result or inbound End since the last Tick, no
    // refusal window open): Tick would do nothing. Game thread.
    bool Idle() const {
        return !dirty_.load(std::memory_order_acquire) && !tally_.Open() && !endTally_.Open() && !malformedTally_.Open();
    }
    // A connection is gone: its outbox is drained with it (one lock section), every receiving stream of it ends
    // Aborted(leaving), every validating one becomes `ending` and ends when its worker result comes. A message that
    // arrives later on that handle is a dead handle and is dropped, until EndAll.
    void OnDisconnect(uint32_t connection);
    // The receiver's own world changed: every receiving non-preWorld stream ends Aborted(world) and is answered
    // End(world); a validating one ends so when its result comes.
    void NoteWorldChange();
    // Session::Stop, after the worker is stopped: every record ends Aborted(leaving), a finished result handed with
    // it, and the table is empty.
    void EndAll();

    // Bytes received and announced over the receiving and validating streams of `type`; false when there are none.
    // Any thread.
    bool Progress(TypeId type, uint64_t& received, uint64_t& total) const;

    // The table's size by state, for the selftest and the status line.
    struct Counts {
        int    receiving = 0;
        int    validating = 0;
        int    ending = 0;
        size_t outbox = 0;
        size_t inbox = 0;
        size_t results = 0;
        uint32_t stale = 0;  // chunks dropped for a stream that was over, since the receiver was made
    };
    Counts Count() const;

private:
    enum class State : uint8_t { Receiving, Validating, Ending, Ended };
    struct Record;
    struct Conn;
    struct OutboxEntry;
    struct Pending;
    struct Posted {
        uint64_t       key = 0;
        ReceiveOutcome outcome;
    };
    struct Inbound {
        Peer           peer;
        BulkEndPayload end{};
    };
    // What a connection's net-thread side counted for the game thread to say: a host's messages dropped at a full
    // outbox, and its malformed ones with the last one's static reason.
    struct ConnCounts {
        int         slot = -1;
        uint32_t    dropped = 0;
        uint32_t    malformed = 0;
        const char* malformedWhy = "";
    };

    Conn* ConnFor_(const Peer& peer);  // null for a connection OnDisconnect closed
    bool EndsPeer_(const Peer& peer) const;  // whether a malformed stream of this peer ends the peer (the reds swap it)
    bool ChargeFlood_(Conn& c, uint64_t nowMs, bool message, size_t len);
    void Malformed_(Conn& c, const char* what, Pending& pend, const char* detail = nullptr);
    bool HostFull_(Conn& c);
    void PushOutbox_(Conn& c, OutboxEntry&& e, Pending& pend);
    void TakeOutbox_(Conn& c, std::vector<OutboxEntry>& take, std::vector<ConnCounts>& counts);
    void SayCounts_(const std::vector<ConnCounts>& counts);
    void Park_(const OutboxEntry& e);
    void Say_(const Pending& pend);
    void Refuse_(Conn& c, const BulkBeginPayload& b, const StreamRef& ref, const TypeSpec* spec, Reason why,
                 Pending& pend);
    void BeginLocked_(Conn& c, const uint8_t* data, int len, Pending& pend);
    void ChunkLocked_(Conn& c, const uint8_t* data, int len, Pending& pend);
    void EndLocked_(Conn& c, const uint8_t* data, int len, Pending& pend);
    OutboxEntry Detach_(Record& r, Reason why, bool sendEnd);
    void SubmitJob_(Record& r);
    void DrainOutbox_(uint32_t onlyConnection);
    void DrainResults_();
    void DrainInbox_();
    void Finish_(OutboxEntry& e, Result* finished);
    void ReleaseCharge_(uint32_t connection, uint64_t charge);
    void Fire_(const Peer& peer, const Pending& pend);

    const TypeRegistry& types_;
    BulkWorker&         worker_;
    Hooks               hooks_;
    DevReds             reds_;
    std::atomic<bool>   devBudget_{false};
    std::atomic<bool>   logStale_{false};
    // Something was queued for the game thread (outbox, result, inbound End) since Tick last drained.
    std::atomic<bool>   dirty_{false};

    mutable std::mutex mu_;
    std::unordered_set<uint32_t>                          closedHandles_;  // OnDisconnect's, until EndAll
    std::unordered_map<uint32_t, std::unique_ptr<Conn>>   conns_;
    std::unordered_map<uint64_t, std::unique_ptr<Record>> records_;
    std::deque<Posted>                                    results_;
    std::deque<Inbound>                                   inbox_;
    // Game thread only (Finish_, SayCounts_, Tick): the Begin refusals and the full outbox, the ends of every type but the
    // Save's, and a host's malformed messages, each in a window of its own so none hides another.
    RefusalTally                                          tally_{"bulk", &Log};
    RefusalTally                                          endTally_{"bulk stream end", &Log};
    RefusalTally                                          malformedTally_{"bulk host malformed", &Log};
    uint32_t                                              gen_ = 1;  // the receiver's world generation
    uint32_t                                              staleTotal_ = 0;
};

// The receiver the session runs, and the progress of its streams of a type for a reader on any thread (the join
// screen's download bar). Progress is false, and zero, with no receiver or no stream of the type open.
void SetCurrentReceiver(BulkReceiver* receiver);
bool ReceiveProgress(TypeId type, uint64_t& received, uint64_t& total);

}  // namespace coop::net::bulk

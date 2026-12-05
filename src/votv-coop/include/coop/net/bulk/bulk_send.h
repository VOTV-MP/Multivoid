// coop/net/bulk/bulk_send.h -- the sending half of the bulk transfer: Send queues one stream of a registered type
// for a connection; the pump (each game tick) hands it to the transport as a Begin, its chunks in order, and
// waits for the receiver's End, which completes it end to end.
//
// ONE OUTSTANDING PER (CONNECTION, TYPE): the next stream of a type begins after the previous one's End arrived.
// Streams of different types interleave chunk by chunk in PRIORITY order; bytes already inside the transport are
// not reordered. At most 4 chunks a tick per connection, through the session's send admission: a send callback
// returning false ends the connection's turn (the next tick retries). Ends owed go ahead of chunks. A client
// paces itself at half of what the host's flood buckets allow (4 MiB/s, 8 messages a second).
// IDS: the connection's counter, from 1, taken when the transport ACCEPTS the Begin, so the ids are contiguous.
// Game thread throughout, except the worker's completions, queued and drained in Tick; every status callback
// runs on the game thread from Tick (or a mutator that cancels), never from inside Send.

#pragma once

#include "coop/net/bulk/bulk_dev.h"
#include "coop/net/bulk/bulk_share.h"
#include "coop/net/bulk/bulk_types.h"
#include "coop/net/bulk/bulk_worker.h"

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace coop::net::bulk {

struct Handle {
    uint32_t value = 0;  // 0 is none
    bool Valid() const { return value != 0; }
    bool operator==(const Handle& o) const { return value == o.value; }
};

enum class SendState : uint8_t {
    Unknown,    // a handle this sender never made, or one that aged out of the finished list
    Queued,     // waiting its turn (behind an earlier stream of the type, or for the peer's world)
    Preparing,  // the worker is taking its CRC and deflate, or it is prepared and waits to Begin
    Sending,    // the Begin is in the transport; chunks are being handed over
    Sent,       // every chunk is handed over; the receiver's End has not come
    Done,       // End(applied): the receiver applied it
    Refused,    // not sent, or the receiver refused it: `reason` says why
    Cancelled,  // ended by Cancel, a world change or a disconnect: `reason` says which
};

struct SendStatus {
    SendState state = SendState::Unknown;
    Reason    reason = Reason::Applied;  // meaningful for Refused and Cancelled
    uint32_t  id = 0;                    // 0 until the transport accepted the Begin
    uint64_t  sentBytes = 0;             // the stream's bytes handed to the transport
    uint64_t  totalBytes = 0;            // the stream's bytes on the wire (the raw size until it is prepared)
    bool      held = false;              // a dev hold is stopping the chunks
};

// What a stream is ABOUT, for a customer whose streams are each the newest word on one object: the object's key and the
// kind of content it carries (a key alone could name two objects of two kinds). A key that is not `set` names nothing.
struct CoalesceKey {
    bool     set = false;
    uint16_t kind = 0;
    uint64_t key = 0;

    static CoalesceKey Of(uint16_t kind, uint64_t key) { return CoalesceKey{true, kind, key}; }
    bool operator==(const CoalesceKey& o) const { return set == o.set && kind == o.kind && key == o.key; }
};

struct SendOptions {
    // Game thread, from Tick or a mutator: the stream reached Done, Refused or Cancelled.
    std::function<void(Handle, const SendStatus&)> onEnd;
    // A newer stream of the same type with an equal set key replaces a queued, unstarted one.
    CoalesceKey coalesceKey;

    // Dev options, read only after SetDevOptions(true) (a drill's row, or the Save's stall row).
    uint8_t holdAtPct = 0;         // stop handing chunks at this share of them; the link and beacon stay alive
    bool    corruptAfterCrc = false;
    bool    skipLocalBound = false;
    // The sender breaking its own rules, read only after SetMisbehave(true) (the row bulk_drill_misbehave).
    bool    skipIdOnce = false;           // this stream's Begin carries an id two past the counter
    bool    skipLocalDirection = false;   // sent in a direction its type refuses
    bool    secondOutstanding = false;    // begins as soon as an earlier stream of the type has begun
    bool    chunkAfterCancel = false;     // one chunk follows the stream's own abort End
};

// MTA: CLatentSendQueue.cpp:46-133 (DoPulse), :161-189 (CancelSend: no cancel once the last packet is out), :298-312
// (SendCancelNotification, in the stream's own channel). Divergences, each with its reason at the code: the transport's
// admission paces the pump, not bytes per elapsed millisecond (MTA's owed-bytes carry needs a send rate we do not own:
// GNS paces, and the send buffer's time rule says when it is full); priority classes on one channel (a picture must not
// wait behind the world save); the receiver's End completes the transfer, so a sender knows the outcome and a stream
// of one type waits for the End of the last (one per connection and type, not per peer).
class BulkSender {
public:
    // At most this many chunks per connection per game tick: a ceiling, since the transport's admission ends a turn
    // sooner. MTA paces by bytes per elapsed millisecond (CLatentSendQueue.cpp:62-83, CLatentTransferManager.cpp:56-75);
    // here admission is the pacer and the speed follows the frame rate up to what admission lets through.
    static constexpr int    kChunksPerTick = 4;
    static constexpr size_t kQueuedPerType = 8;  // unstarted streams per (connection, type)
    // The Ends owed to one connection's peer that wait for the pump (the receiver's, and our own aborts). The receiver
    // owes at most one per Begin it read, and its own outbox is bounded, so past this QueueEnd answers false and the
    // End stays in the receiver's outbox: an End is never dropped on this side.
    static constexpr size_t kOutLimit = 128;

    struct Hooks {
        // The connection behind a slot; a Peer with connection 0 is no connection.
        std::function<Peer(int slot)> peerOf;
        // Whether the peer's world is up (a non-preWorld type waits for it).
        std::function<bool(const Peer&)> worldReady;
        // One message into the transport: false means admission refused and nothing was sent; the message stays first.
        std::function<bool(const Peer&, WireKind, const void* payload, int len)> send;
        // Whether the transport would take `payloadBytes` more for the peer right now: asked before a chunk is copied, so
        // a saturated link costs a refused tick nothing. Optional (null reads as yes). It counts the refusal itself.
        std::function<bool(const Peer&, size_t payloadBytes)> admits;
        // Every peer a stream may go to now (SendToReady).
        std::function<void(std::vector<Peer>&)> readyPeers;
        // What the peer's link measurably delivers per second (0 when none yet): the Picture streams of other connections
        // are held to a share of it while a Save streams (bulk_share.h). Optional.
        std::function<int64_t(const Peer&)> goodputBps;
        // A Begin the transport accepted (the save's fake-link origin is stamped here); optional.
        std::function<void(const Peer&, TypeId, uint32_t id)> beginSent;
        // The other side's End named no stream of ours: a client's is a violation, a host's is logged.
        ViolationFn violation;
    };

    BulkSender(const TypeRegistry& types, BulkWorker& worker);
    ~BulkSender();
    BulkSender(const BulkSender&) = delete;
    BulkSender& operator=(const BulkSender&) = delete;

    void SetHooks(Hooks hooks);
    void SetDevOptions(bool on) { devOptions_ = on; }
    void SetMisbehave(bool on) { misbehave_ = on; }
    // The drill's red arms, before the first Send (bulk_dev.h).
    void SetReds(const DevReds& reds) { reds_ = reds; }

    // Queues `bytes` as a stream of `type` to the connection behind `slot`; `meta` is kMetaBytes bytes or null. The
    // handle is always valid: a stream refused here (an unregistered type, a refused direction, a bound, no
    // connection) is already Refused when read, and its callback comes at the next Tick.
    Handle Send(int slot, TypeId type, const uint8_t* meta, BytesPtr bytes, const SendOptions& opts);
    // The same bytes, shared, to every peer SendToReady names; one handle each.
    std::vector<Handle> SendToReady(TypeId type, const uint8_t* meta, BytesPtr bytes, const SendOptions& opts);
    // Ends the stream: unstarted, it simply goes; started, a BulkEnd(sender) follows its chunks, and the type's next
    // Begin waits for the receiver's answer. False for an unknown or finished handle, and for a stream whose last chunk
    // is already handed over (`Sent`): too late, as in MTA, and it stays Sent until the receiver's End.
    bool Cancel(Handle h);
    SendStatus Status(Handle h) const;

    // Each game tick: the worker's prepared streams, the Begins and chunks, the callbacks.
    void Tick(uint64_t nowMs);
    // No stream, no queued message, no prepared result and no callback: Tick would do nothing. Game thread.
    bool Idle() const;
    // An End the receiver owes the other side (the receiver's queueEnd hook): sent ahead of chunks. False when the
    // connection already holds kOutLimit messages: the caller keeps the End and offers it again.
    bool QueueEnd(const Peer& peer, const BulkEndPayload& end);
    // The other side's End (receiver) about one of our streams (the receiver's inboundEnd hook).
    void OnInboundEnd(const Peer& peer, const BulkEndPayload& end);
    // A connection is gone: its streams are Cancelled(leaving) and its queue is dropped.
    void OnDisconnect(uint32_t connection);
    // The sender's world changed: every non-preWorld stream is Cancelled(world), started ones with their abort End.
    void NoteWorldChange();
    // Session::Stop, after the worker is stopped: every stream Cancelled(leaving).
    void EndAll();

    size_t LiveStreams() const;  // for the selftest and the status line

private:
    struct Entry;
    struct Conn;
    struct Fire {
        Handle                                         handle;
        SendStatus                                     status;
        std::function<void(Handle, const SendStatus&)> cb;
    };
    // A finished send job. `group` non-zero: the job served every stream of that SendToReady group, and `handle` is the
    // one that submitted it.
    struct Prepared {
        uint32_t    handle = 0;
        uint32_t    group = 0;
        SendOutcome outcome;
    };
    // The streams one SendToReady made from one buffer share ONE CRC and deflate: the first to be prepared submits the
    // job, the rest wait on it or take its finished outcome. Erased when its last stream has taken or lost it.
    struct Group {
        uint32_t              members = 0;
        bool                  submitted = false;
        bool                  done = false;
        SendOutcome           outcome;
        std::vector<uint32_t> waiters;
    };

    Handle Send_(int slot, TypeId type, const uint8_t* meta, BytesPtr bytes, const SendOptions& opts, uint32_t group);
    void ApplyOutcome_(Entry& e, const SendOutcome& out);
    void LeaveGroup_(Entry& e);
    void PostPrepared_(Prepared&& p);
    Conn& ConnFor_(const Peer& peer);
    void RefuseNow_(Handle h, const SendOptions& opts, Reason why, uint64_t total);
    void Terminate_(Conn& c, Entry* e, SendState final, Reason why);
    void CancelEntry_(Conn& c, Entry& e, Reason why);
    void QueueAbort_(Conn& c, Entry& e, Reason why);
    SendStatus StatusOf_(const Entry& e) const;
    void SubmitPrepares_(Conn& c);
    void DrainPrepared_();
    void Pump_(Conn& c, uint64_t nowMs);
    Entry* PickNext_(Conn& c);
    int Rank_(const Entry& e) const;
    bool BeginAllowed_(const Conn& c, const Entry& e) const;
    bool HeldNow_(Entry& e);
    bool SendBegin_(Conn& c, Entry& e, uint64_t nowMs);
    bool SendChunk_(Conn& c, Entry& e, uint64_t nowMs);
    bool SaveStreamingElsewhere_(const Conn& c) const;
    void FlushFires_();
    void RingPush_(Handle h, const SendStatus& st);

    const TypeRegistry& types_;
    BulkWorker&         worker_;
    Hooks               hooks_;
    bool                devOptions_ = false;
    bool                misbehave_ = false;
    DevReds             reds_;
    Share               share_;

    uint32_t                                            nextHandle_ = 1;
    uint32_t                                            nextGroup_ = 1;
    std::unordered_map<uint32_t, Group>                 groups_;
    std::unordered_map<uint32_t, std::unique_ptr<Conn>> conns_;
    std::unordered_map<uint32_t, Entry*>                byHandle_;
    std::deque<std::pair<uint32_t, SendStatus>>         finished_;  // the last streams' final status, for Status
    std::vector<Fire>                                   fire_;
    bool                                                flushing_ = false;
    bool                                                strayEndSaid_ = false;
    std::vector<uint8_t>                                scratch_;   // one chunk's wire payload

    std::mutex            resultsMu_;
    std::deque<Prepared>  results_;  // the worker's finished send jobs
    std::atomic<bool>     resultsPending_{false};
};

// The sender the session runs: the customers call these (the Save from its pump, the drills, later the pictures).
void SetCurrentSender(BulkSender* sender);
Handle Send(int slot, TypeId type, const uint8_t* meta, BytesPtr bytes, const SendOptions& opts = {});
std::vector<Handle> SendToReady(TypeId type, const uint8_t* meta, BytesPtr bytes, const SendOptions& opts = {});
bool Cancel(Handle h);
SendStatus Status(Handle h);

}  // namespace coop::net::bulk

// coop/net/bulk/bulk_receive_detail.h -- the receiver's private records, shared by its two files (bulk_receive.cpp: the
// net thread's messages and the table; bulk_receive_drain.cpp: the game thread's drain). Internal to those two files.

#pragma once

#include "coop/net/bulk/bulk_receive.h"

namespace coop::net::bulk {

// The key of a stream's record: the arrival connection handle and the stream's id.
constexpr uint64_t RecordKey(uint32_t connection, uint32_t id) { return (static_cast<uint64_t>(connection) << 32) | id; }

// What a message decided, acted on after the table lock is released: a violation of its sender, and the one log line
// the message owes (nothing is logged under the lock).
struct BulkReceiver::Pending {
    enum class Said : uint8_t { None, HostChunkAbove, Stale, InboxFull };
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
    uint32_t                  endsDropped = 0;     // a host's messages dropped at a full outbox, till the drain says them
    uint32_t                  malformed = 0;       // a host's malformed messages, till the drain says them
    const char*               malformedWhy = "";   // the last one's reason (a static string)
    uint32_t                  inboxed = 0;         // whose=1 Ends of this connection waiting in inbox_
    uint32_t                  inboxDropped = 0;    // the host's Ends dropped past kInboxLimit
    std::deque<OutboxEntry>   outbox;
};

}  // namespace coop::net::bulk

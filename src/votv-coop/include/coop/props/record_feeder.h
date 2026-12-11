// coop/props/record_feeder.h -- the per-peer FEEDER of the two lanes whose payload can pass the blob ceiling: a prop's save
// record (prop_save_data) and a container's contents (container_contents_sync). A blob over MaxBlobBytes() crosses as ONE bulk
// stream of type kTypeRecord, which is not ordered against the Default lane the small blobs ride. So a key that is over the
// ceiling, or already waits or streams to a peer, goes through that peer's feeder and never on the small path: it is marked
// DIRTY, and at its turn the lane's own capture builds the state of that moment. The newest value wins, nothing is queued
// twice, and an older stream can never land after a newer publish: the newer one waits behind it on the same peer.
// One feeder per (connection handle, lane): one stream outstanding, one entry per key in publish order, one key a tick. A
// stream's end is only RECORDED by the sender's callback and acted on at the next Tick: a transient ending keeps the key dirty
// on a backoff, a refusal drops it and LATCHES its content by hash, the peer leaving or its world changing clears the feeder.
// A key's first crossing waits for the peer's backlog and join queue to empty. MTA keeps its latent transfers on their own
// channel (CLatentTransferManager) and leaves their order against element packets to the data's owner; here the owner is the
// lane, which publishes full state, so keeping the newest per key is exact. Game thread throughout.

#pragma once

#include "coop/net/bulk/bulk_send.h"
#include "coop/net/protocol.h"
#include "coop/player/slot_mask.h"   // kMaxPeers

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace coop::net { class Session; }

namespace coop::props::record_feeder {

enum class Lane : uint8_t { Record = 0, Contents = 1 };
inline constexpr size_t kLaneCount = 2;

// A record's key string, or a container's element id as decimal text.
struct FeedKey {
    uint8_t      lane = 0;
    std::wstring key;
    bool operator<(const FeedKey& o) const { return lane != o.lane ? lane < o.lane : key < o.key; }
    bool operator==(const FeedKey& o) const { return lane == o.lane && key == o.key; }
};
// The contents lane's key is its container's element id as decimal text; false when the text is not one.
FeedKey ContentsKey(uint32_t eid);
bool ContentsEid(const FeedKey& k, uint32_t& eid);


// The raw bytes of one stream: the type's own bound (bulk_receive's inflate check against TypeSpec::maxRawBytes), and the
// smaller one a client's stream to the host carries (the host's parse of a record is a game-thread apply). The client's is 256 KB,
// which sheet H-N2 had at 128 KB: a loaded drone storage a client throws measures 141 KB, and a bound under it drops the thrower's
// only copy. Each lane's own bound is the same number, so there is no second check beside these.
inline constexpr uint32_t kMaxRawBytes = 512u * 1024u;
inline constexpr uint32_t kClientMaxRawBytes = 256u * 1024u;
// The bytes of relayed bodies (Kept) one peer's feeder holds at once. A hostile client lands a record per intent window, each copy
// would sit in every other peer's feeder; past this the feeder's oldest kept key is dropped, said once per peer.
inline constexpr size_t kMaxKeptBytes = 1024u * 1024u;

// What a lane's small path sends beside the blob, and what its post-send bookkeeping reads back.
struct SendHead {
    coop::net::ReliableKind kind = coop::net::ReliableKind::PropSaveData;
    uint64_t hash = 0;        // the lane's content hash of the capture (contents: the records' hash)
    uint8_t  flags = 0;       // contents: the arming flags that rode the slice
    bool     fanout = false;  // the publish was a fan-out and not a send to one slot (in: the entry's, out: kept)
    bool     birth = false;   // contents: a client's thrown container's birth slice
    uint32_t records = 0;     // contents: the record count, for the line the lane logs
};

// A body the lane keeps for one publish that cannot be rebuilt from live state (RepublishLanded: a client's bytes relayed). One
// body is shared by every slot's entry, never copied per slot.
struct Kept {
    std::shared_ptr<const std::vector<uint8_t>> body;
    SendHead                                    head;
};

// What each lane registers once. All of them run on the game thread.
struct LaneOps {
    // Builds the key's blob from live state, no sending. False when it cannot be built now (declined: the key stays dirty).
    bool (*capture)(const FeedKey& key, std::vector<uint8_t>& body, SendHead& head) = nullptr;
    // The lane's blob_chunks send to ONE slot. False when the transport refused it.
    bool (*sendSmall)(int slot, const FeedKey& key, const std::vector<uint8_t>& body, const SendHead& head) = nullptr;
    // The lane's post-send bookkeeping, run when the feeder actually sends (`bulk`: as a stream, else as chunks).
    void (*sent)(int slot, const FeedKey& key, const std::vector<uint8_t>& body, const SendHead& head, bool bulk) = nullptr;
    // Whether the key's prop or container still exists on this sender.
    bool (*alive)(const FeedKey& key) = nullptr;
    // The largest blob its small path sends: a body over it is a stream.
    size_t (*smallCeiling)() = nullptr;
};

// How a bulk stream's end is read: the sender's status and the receiver's reason, in one of four classes.
enum class EndClass : uint8_t {
    Done,            // the receiver applied it
    Transient,       // Busy, PreWorld, Abort: the key stays dirty, the backoff applies
    Deterministic,   // the same bytes would be refused again: dropped and latched
    PeerGone,        // Leaving, World: the peer's whole feeder goes
};

EndClass Classify(coop::net::bulk::SendState state, coop::net::bulk::Reason reason);

using EndFn = std::function<void(uint32_t handle, coop::net::bulk::SendState, coop::net::bulk::Reason)>;

// What the feeder needs of the world around it; the session's wiring fills it in Install, the selftest's model its own.
struct Env {
    std::function<uint64_t()>                       nowMs;
    std::function<uint32_t(int slot)>               connectionOf;   // the slot's connection handle, 0 = none
    std::function<bool(int slot)>                   crossingClear;  // the slot's Default backlog and join queue are empty
    std::function<size_t(int slot)>                 bulkCap;        // the raw bytes a stream to this slot may carry
    // Starts a stream of `body` for the lane to the slot; returns its handle's value. `onEnd` reports how it ended.
    std::function<uint32_t(int slot, Lane, const std::vector<uint8_t>& body, EndFn onEnd)> bulkSend;
    // The selftest's model feeder: no log line and no drill event, so a model key never reads as a real stream.
    bool quiet = false;
    // The drill's red record_feeder_off: no stickiness. Set by Install from the config row; the selftest's model keeps it off.
    bool redFeederOff = false;
};

class Feeder {
public:
    static constexpr size_t   kMaxDirtyPerPeer = 512;
    static constexpr int      kMaxTries = 8;
    static constexpr uint64_t kBackoffMs = 250;   // doubled per attempt
    static constexpr size_t   kMaxLatched = 256;

    void SetEnv(Env env) { env_ = std::move(env); }
    void SetLane(Lane lane, const LaneOps& ops) { ops_[static_cast<size_t>(lane)] = ops; }

    // The publish's question for one target slot, before it captures: this key already waits in the slot's feeder or streams to it.
    bool Held(const FeedKey& key, int slot) const;
    // The publish's routing for one target slot: true when the key goes through the feeder (it is marked dirty, keeping its first
    // place, the newest value to win), false when the caller sends it small. `bodyBytes` is the capture's size (0: not captured,
    // the key is held); `fanout` says the publish was a fan-out; `kept` a body that cannot be re-captured.
    bool Take(const FeedKey& key, int slot, size_t bodyBytes, bool fanout, const Kept* kept = nullptr);

    // One turn per feeder per tick.
    void Tick();
    // The sender's end callback: only records.
    void NoteEnd(uint32_t connection, Lane lane, uint32_t handle, coop::net::bulk::SendState st, coop::net::bulk::Reason why);

    void OnPeerGone(int slot);
    void Clear();

    // For the drills and the selftest.
    size_t DirtyCount(int slot, Lane lane) const;
    bool Streaming(int slot, Lane lane) const;
    bool Latched(int slot, const FeedKey& key) const;
    size_t Feeders() const { return peers_.size(); }
    // The largest blob the lane's small path sends (0 when the lane is not registered).
    size_t Ceiling(Lane lane) const { const auto f = ops_[static_cast<size_t>(lane)].smallCeiling; return f ? f() : 0; }

private:
    struct Entry {
        uint64_t order = 0;           // first-publish order; a re-mark keeps it
        bool     fanout = false;
        bool     crossed = false;     // a stream of this key has gone to the peer: the first-crossing wait is over
        int      tries = 0;
        uint64_t nextTryMs = 0;
        std::shared_ptr<const std::vector<uint8_t>> kept;   // a relayed body (Kept), shared with the other slots' entries
        SendHead keptHead;
    };
    struct PeerFeed {
        int      slot = -1;
        std::map<FeedKey, Entry> dirty;
        uint64_t nextOrder = 1;
        bool     inflight = false;
        uint32_t inHandle = 0;
        FeedKey  inKey;
        uint64_t inHash = 0;
        int      inTries = 0;
        bool     inFanout = false;
        std::map<FeedKey, uint64_t> latch;   // the refused content's hash, per key
        std::set<FeedKey> warned;            // the keys a refusal was said for, once
        // The one key that streams while the dirty set is full: a publish of it must not go small behind its own stream, and cannot
        // be marked yet. At most one, since one stream is outstanding; marked when room appears, else said once and dropped.
        bool     hasPending = false;
        bool     pendingFanout = false;
        bool     keptWarned = false;         // a kept key was dropped for the byte bound, said once
    };
    struct EndNote {
        uint32_t connection; uint8_t lane; uint32_t handle;
        coop::net::bulk::SendState state; coop::net::bulk::Reason reason;
    };
    using PeerKey = std::pair<uint32_t, uint8_t>;

    const PeerFeed* Find_(int slot, Lane lane) const;
    void DrainEnds_(uint64_t now);
    void Turn_(const PeerKey& pk, PeerFeed& pf, uint64_t now);
    void Backoff_(PeerFeed& pf, const FeedKey& k, uint64_t now, const char* why);
    void Latch_(PeerFeed& pf, const FeedKey& k, uint64_t hash, const char* why);
    void PromotePending_(PeerFeed& pf);
    void MakeRoomForKept_(PeerFeed& pf, const FeedKey& key, size_t incoming);

    Env env_;
    LaneOps ops_[kLaneCount];
    std::map<PeerKey, PeerFeed> peers_;
    std::vector<EndNote> ends_;
};

// The process's feeder, and the lanes' calls into it.
Feeder& Get();
// A lane registers its operations once, when it installs.
void RegisterLane(Lane lane, const LaneOps& ops);

// What a lane's publish of one body to its target slots came to. `ok`: no small send was refused (a key the feeder took counts as
// accepted: it is sent at its turn). `refused` names each slot whose small send was refused, -1 for a whole broadcast.
struct SendResult {
    bool ok = true;
    bool smallSent = false;   // at least one small send took
    bool routed = false;      // at least one slot's feeder took the key
    int  refused[coop::players::kMaxPeers] = {};
    int  refusedCount = 0;
};

// The one routing both lanes publish through. The target slots are the broadcast's own: every slot connected and world-ready for
// toSlot < 0, else that slot. A key the feeder holds for a slot, or a body over the lane's ceiling, goes to that slot's feeder;
// every other slot gets the small blob as today, and with no feeder entry anywhere the broadcast is unchanged. `fanout`: the
// publish was to every peer; `kept`: a body that cannot be rebuilt from live state.
SendResult Send(coop::net::Session* s, int toSlot, const FeedKey& key, const std::vector<uint8_t>& body,
                coop::net::ReliableKind kind, uint32_t (*nextSeq)(), bool fanout, const Kept* kept = nullptr);

// True when every target slot already holds the key: it is marked dirty again in each, and the caller need not capture it.
bool AllHeld(coop::net::Session* s, int toSlot, const FeedKey& key, bool fanout);

// The session's wiring: the connection handles, the backlog test, the bulk sender. Once per session, from the props subsystem.
void Install(coop::net::Session* session);
void Tick();
void OnPeerGone(int slot);
void OnDisconnect();

namespace dev {   // the bulk record drill (coop/dev/bulk_record_drill) reads the feeder at these events
enum class Event : uint8_t { Streamed, Done, Refused };   // a stream begun, a stream the receiver applied, a body refused by the red
// Called on the game thread, inside the feeder's tick or a lane's publish; `hash` is the body's Fnv64 and `bytes` its size (0 for Done).
using Observer = void (*)(Event ev, const FeedKey& key, int slot, size_t bytes, uint64_t hash);
void SetObserver(Observer fn);
}  // namespace dev

// A pure-model selftest (a fake world, no session): returns true when every check passed.
bool RunSelftest();

}  // namespace coop::props::record_feeder

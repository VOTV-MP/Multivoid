// coop/content_fetch/fetch_serve.h -- the host's side of the asks: a queue per slot, two streams of it at a time handed to
// the sender, and a bucket for repeats. A free turn goes round the slots. No global, no engine, no session: bytes, the
// upload share, the sender and the denial message are calls handed in. Game thread.
//
// A file its kind is still reading stays queued and the slot's next ask is looked at.
//
// Every ask of an honest guest is answered. It has at most four out and never two for one id in one world, so a second ask
// for a queued id, one past the queue and one of an unknown kind are dropped. A second ask for an id on its way can be
// honest: the guest has the whole file and its End has not arrived here. It is marked on the flight: a delivered end
// queues it once more as a repeat, an undelivered end is answered by its one denial. A repeat, an id this slot was sent
// before, is not denied: it waits in the queue for its token, and first asks go ahead of it. MTA bounds a peer's requests
// by a rate too (CHTTPD.cpp:40, CConnectHistory: 20 per 10 s); here the rate bounds repeats only.
// Private to coop/content_fetch.

#pragma once

#include "coop/content_fetch/fetch_types.h"
#include "coop/player/slot_count.h"  // kMaxPeers

#include <deque>
#include <functional>
#include <unordered_set>
#include <vector>

namespace coop::content_fetch {

class FetchServe {
public:
    static constexpr int      kStreamsPerSlot = 2;
    static constexpr size_t   kQueuePerSlot = 32;
    static constexpr uint32_t kRepeatBurst = 8;
    static constexpr uint64_t kRepeatRefillMs = 5'000;
    static constexpr size_t   kSentMax = 1024;   // past it the ids the host no longer gives out leave the repeat memory

    struct Calls {
        std::function<bool(uint8_t kind)> known;
        std::function<uint32_t(uint8_t kind, const Id& id)> sizeOf;   // 0: not given out
        std::function<coop::net::bulk::BytesPtr(uint8_t kind, const Id& id)> bytesOf;   // only once allows() passed
        std::function<Ready(uint8_t kind, const Id& id)> readyOf;   // after allows(), before bytesOf; unset: Yes
        std::function<void(int slot, uint8_t kind, const Id& id, DenyWhy why)> deny;
        // The host's upload share: whether these bytes may start now, and the charge once they have.
        std::function<bool(uint64_t nowMs, int slot, uint8_t kind, const Id& id, size_t bytes)> allows;
        std::function<uint32_t(uint64_t nowMs, int slot, uint8_t kind, const Id& id, size_t bytes)> spend;   // the charge's number
        // The stream of that charge was delivered: how long it took is the share's to use.
        std::function<void(int slot, uint32_t charge, uint64_t startMs, uint64_t endMs)> delivered;
        // Hands a stream to the sender; its end comes back through StreamEnded with the same epoch.
        std::function<bool(int slot, uint32_t epoch, uint8_t kind, const Id& id, const coop::net::bulk::BytesPtr& bytes)> start;
    };

    void SetCalls(Calls calls) { calls_ = std::move(calls); }
    // The content drill's red (never set in play): a denial is decided and not sent.
    void SetMuteDenials(bool mute) { mute_ = mute; }

    enum class Answer : uint8_t { Queued, Denied, NotAPeer, UnknownKind, Duplicate, QueueFull };
    Answer OnWant(int slot, uint8_t kind, const Id& id);
    void Tick(uint64_t nowMs);
    void StreamEnded(int slot, uint32_t epoch, uint8_t kind, const Id& id, bool delivered, uint64_t nowMs);
    bool IsServing(uint8_t kind, const Id& id) const;   // in a slot's sender; a queued ask does not count

    void PeerLeft(int slot);   // its asks and its repeat memory go
    void WorldChange();        // the repeat memory goes; what is asked stays, to be answered
    void Disconnect();

    size_t Queued(int slot) const;
    int InFlight(int slot) const;
    uint32_t Denials(DenyWhy why) const;   // decided, sent or not
    uint32_t DenialsOwed() const;

private:
    struct Waiting {
        FileKey file;
        bool    repeat = false;
    };
    struct Flight {
        FileKey file;
        bool    again = false;   // asked once more while it flies
        uint64_t startMs = 0;    // when it was handed to the sender
        uint32_t charge = 0;     // its charge on the upload share
    };
    struct Slot {
        std::deque<Waiting>                      queue;
        std::vector<Flight>                      flying;
        std::unordered_set<FileKey, FileKeyHash> sent;
        uint32_t                                 tokens = kRepeatBurst;
        uint64_t                                 refillAt = 0;   // 0: the bucket is full
        uint32_t                                 epoch = 0;      // moves on when the occupant leaves
    };

    static bool Valid_(int slot) { return slot >= 1 && slot < coop::players::kMaxPeers; }
    // The slot's stream of `file` in the sender, null when there is none.
    static const Flight* FlightOf_(const Slot& s, const FileKey& file);
    void Deny_(int slot, const FileKey& file, DenyWhy why);
    void Refill_(Slot& s, uint64_t nowMs);
    void Remember_(Slot& s, const FileKey& file);
    void Serve_(int slot, uint64_t nowMs);

    Calls    calls_;
    bool     mute_ = false;
    Slot     slots_[coop::players::kMaxPeers];
    int      lastServed_ = 0;   // the slot whose stream started last; 0 before any
    uint32_t denied_[kDenyWhyMax + 1] = {};
};

}  // namespace coop::content_fetch

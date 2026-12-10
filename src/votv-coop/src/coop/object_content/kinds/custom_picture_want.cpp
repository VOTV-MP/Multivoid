// coop/object_content/kinds/custom_picture_want.cpp -- the asks a client has outstanding for custom pictures (see
// coop/object_content/kinds/custom_picture.h). A client is sent a picture only after it asked for that id: the stream's
// admit finds the ask by the stream's key (the id's first 8 bytes) and CONSUMES it, so a stream nobody asked for, and a
// second stream for one ask, never reach the decoder. MTA's resource downloads are answered to the one request that named
// them (CResourceFileDownloadManager.cpp), and Source's downloads likewise (cl_downloadfilter); ours is one ask per id.
//
// One mutex: the game thread writes the table (Add, End, Clear) and the net thread's admit reads and consumes. A world
// change clears the table and bumps a generation; a stream admitted before it is dropped at its apply by the generation.
//
// The client's Wants are paced: ids wait in a queue and go out only while the content policy lets a fetch go (MayFetch) and
// fewer than kMaxOutstanding asks are out. The host's half answers each Want (a repeat only while the same id is queued or on its way), two streams at a time to a slot,
// from a queue of 32 per slot, under the lane's egress budget: MTA sends a resource's files to a client that asked for what
// its checksum says it lacks (CPacketHandler.cpp:5280-5296), and Source's server serves a download the client requested.

#include "custom_picture_detail.h"

#include "coop/content_policy/policy.h"
#include "coop/content_policy/transfer_hud.h"
#include "coop/net/session.h"
#include "coop/object_content/kinds/custom_picture.h"   // kKind
#include "coop/object_content/content_detail.h"   // Sess, the budget and SendTo: the lane's own calls
#include "coop/player/slot_count.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <atomic>
#include <deque>
#include <iterator>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace coop::object_content::custom_picture::want {
namespace {

namespace CP = coop::content_policy;
namespace D = coop::object_content::detail;

struct Ask {
    uint32_t bytes = 0;         // the host's announced size: a stream may not be longer
    bool     streaming = false; // its stream was admitted: the ask is consumed
};

std::mutex                                   g_mu;
std::unordered_map<Id, Ask, IdHash>          g_asks;
std::unordered_map<Key, Id>                  g_byPrefix;   // the stream's key to the id it asks for
uint32_t                                     g_generation = 1;
std::atomic<uint32_t>                        g_refused{0};
Counts                                       g_counts;     // under g_mu

struct Queued_ {
    Id       id;
    uint32_t bytes = 0;
};
std::deque<Queued_> g_queue;   // game thread

// The transfer line follows the counts: a refusal is never shown as a download, a failed id is counted failed. Game thread.
void Publish() {
    Counts c;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        c = g_counts;
    }
    CP::transfer_hud::Progress p;
    p.total = c.asked;
    p.done = c.landed;
    p.failed = c.failed;
    p.bytesTotal = c.bytesAsked;
    p.bytesDone = c.bytesLanded;
    CP::transfer_hud::Update(CP::Kind::Pictures, p);
}

}  // namespace

Added Add(const Id& id, uint32_t bytes) {
    // The store is the game thread's alone: asked before the net thread's lock is taken.
    const store::Standing standing = store::StandingOf(id);
    std::lock_guard<std::mutex> lk(g_mu);
    if (g_asks.find(id) != g_asks.end()) return Added::Known;
    if (standing == store::Standing::Held || standing == store::Standing::Refused) return Added::Refused;
    if (standing == store::Standing::Collides) return Added::Collides;
    if (g_byPrefix.find(PrefixOf(id)) != g_byPrefix.end()) return Added::Collides;
    if (g_asks.size() >= kMaxWants) return Added::Full;
    g_asks[id] = Ask{bytes, false};
    g_byPrefix[PrefixOf(id)] = id;
    ++g_counts.asked;
    g_counts.bytesAsked += bytes;
    return Added::New;
}

bool Admit(Key key, uint32_t totalBytes, Expected& expected) {
    std::lock_guard<std::mutex> lk(g_mu);
    const auto byPrefix = g_byPrefix.find(key);
    if (byPrefix != g_byPrefix.end()) {
        Ask& ask = g_asks[byPrefix->second];
        // A stream longer than announced is refused and leaves the ask to a stream that is not.
        if (!ask.streaming && totalBytes <= ask.bytes) {
            ask.streaming = true;
            expected.set = true;
            expected.generation = g_generation;
            for (size_t i = 0; i < kIdBytes; ++i) expected.id[i] = byPrefix->second[i];
            return true;
        }
    }
    g_refused.fetch_add(1, std::memory_order_relaxed);
    return false;
}

void End(const Id& id, uint32_t generation, bool landed) {
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (generation != g_generation) return;   // a world change ended it already
        const auto it = g_asks.find(id);
        if (it == g_asks.end()) return;
        if (landed) {
            ++g_counts.landed;
            g_counts.bytesLanded += it->second.bytes;
        } else {
            ++g_counts.failed;
        }
        g_asks.erase(it);
        g_byPrefix.erase(PrefixOf(id));
    }
    Publish();
}

void Cancel(const Id& id) {
    {
        std::lock_guard<std::mutex> lk(g_mu);
        const auto it = g_asks.find(id);
        if (it == g_asks.end()) return;
        --g_counts.asked;
        g_counts.bytesAsked -= it->second.bytes;
        g_asks.erase(it);
        g_byPrefix.erase(PrefixOf(id));
    }
    Publish();
}

void Clear() {
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_asks.clear();
        g_byPrefix.clear();
        g_counts = Counts{};
        ++g_generation;
    }
    Publish();
}

uint32_t Generation() {
    std::lock_guard<std::mutex> lk(g_mu);
    return g_generation;
}

bool Current(uint32_t generation) { return generation == Generation(); }

size_t Count() {
    std::lock_guard<std::mutex> lk(g_mu);
    return g_asks.size();
}

uint32_t TakeRefused() { return g_refused.exchange(0, std::memory_order_relaxed); }

Counts CountsNow() {
    std::lock_guard<std::mutex> lk(g_mu);
    return g_counts;
}

// ---- the client's Wants ----

void Queue(const Id& id, uint32_t bytes) {
    for (const Queued_& q : g_queue)
        if (q.id == id) return;
    if (g_queue.size() >= kMaxWants) return;   // the table's rows are at most 256, so is what waits for them
    g_queue.push_back(Queued_{id, bytes});
}

void Withdraw(const Id& id) {
    for (auto it = g_queue.begin(); it != g_queue.end(); ++it) {
        if (it->id != id) continue;
        g_queue.erase(it);
        return;
    }
}

size_t Queued() { return g_queue.size(); }

void ClearQueued() { g_queue.clear(); }

void Pump() {
    if (g_queue.empty() || !CP::MayFetch(CP::Kind::Pictures)) return;   // parked until the policy lets a fetch go
    coop::net::Session* const session = D::Sess();
    if (!session || D::IsHost() || !session->connected()) return;
    while (!g_queue.empty() && Count() < kMaxOutstanding) {
        const Queued_ next = g_queue.front();
        switch (Add(next.id, next.bytes)) {
        case Added::New: {
            coop::net::PictureWantPayload w{};
            std::copy(next.id.begin(), next.id.end(), w.id);
            if (!session->SendReliable(coop::net::ReliableKind::PictureWant, &w, sizeof(w))) {
                Cancel(next.id);   // it could not leave: it stays queued for the next tick
                return;
            }
            g_queue.pop_front();
            Publish();
            break;
        }
        case Added::Collides:
            NoteRefusal(0, "a picture whose id shares its first 8 bytes with another the client holds or asked for");
            g_queue.pop_front();
            break;
        case Added::Known:
        case Added::Refused:
        case Added::Full:
            g_queue.pop_front();   // asked for, held or refused already: nothing to ask
            break;
        }
    }
}

// ---- the host's answers ----

namespace {

// A client may ask for an id again (it evicted the picture, or switched its policy off and on): a Want is refused as a repeat only
// while the same id is queued or in flight for the slot. What a repeat costs is what bounds every answer: the slot's queue, its
// two streams and the lane's egress budget. The repeats are counted and told once, when the slot leaves.
struct Slot {
    std::deque<Id>                       queue;       // Wants accepted, waiting for a stream
    std::vector<Id>                      flying;      // the ids whose streams are on their way (at most kStreamsPerSlot)
    std::unordered_set<Id, IdHash>       sent;        // ids a stream was started for: a Want for one is a repeat (counted)
    uint32_t                             repeats = 0;
    int                                  inFlight = 0;
    uint32_t                             epoch = 0;   // moves on when the slot's occupant leaves: a late stream end is not its successor's
};
Slot g_slots[coop::players::kMaxPeers];

// The sent set is a count of repeats and nothing else: it keeps only ids the host still holds bytes for, so it never outgrows
// what the cache can name.
constexpr size_t kSentMax = 4 * host::kCacheMax;

bool Valid(int slot) { return slot >= 1 && slot < coop::players::kMaxPeers; }

bool IsQueued(const Slot& s, const Id& id) { return std::find(s.queue.begin(), s.queue.end(), id) != s.queue.end(); }
bool IsFlying(const Slot& s, const Id& id) { return std::find(s.flying.begin(), s.flying.end(), id) != s.flying.end(); }

void MarkStarted(Slot& s, const Id& id) {
    s.flying.push_back(id);
    ++s.inFlight;
    if (s.sent.size() >= kSentMax) {
        for (auto it = s.sent.begin(); it != s.sent.end();) it = host::BytesOf(*it) ? std::next(it) : s.sent.erase(it);
    }
    s.sent.insert(id);
}

void MarkEnded(Slot& s, const Id& id) {
    const auto it = std::find(s.flying.begin(), s.flying.end(), id);
    if (it != s.flying.end()) s.flying.erase(it);
    if (s.inFlight > 0) --s.inFlight;
}

}  // namespace

void OnWant(int slot, const Id& id) {
    if (!Valid(slot)) return;
    const uint8_t from = static_cast<uint8_t>(slot);
    if (!host::BytesOf(id)) {
        NoteRefusal(from, "a Want for a picture the host never announced");
        return;
    }
    Slot& s = g_slots[slot];
    if (IsQueued(s, id) || IsFlying(s, id)) {
        NoteRefusal(from, "a Want for a picture already queued or on its way to this peer");
        return;
    }
    if (s.queue.size() >= kQueuePerSlot) {
        NoteRefusal(from, "a Want past the peer's queue");
        return;
    }
    if (s.sent.find(id) != s.sent.end()) ++s.repeats;   // asked for again after a stream ended: answered again
    s.queue.push_back(id);
}

void ServeTick(uint64_t nowMs) {
    coop::net::Session* const session = D::Sess();
    if (!session || !D::IsHost()) return;
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        Slot& s = g_slots[slot];
        while (!s.queue.empty() && s.inFlight < kStreamsPerSlot) {
            const Id id = s.queue.front();
            const host::BytesPtr bytes = host::BytesOf(id);
            if (!bytes) {   // the host forgot it (its cache moved on): nothing to send
                s.queue.pop_front();
                NoteRefusal(static_cast<uint8_t>(slot), "a Want for a picture the host no longer keeps");
                continue;
            }
            const D::BoardKey board{kKind, PrefixOf(id)};
            if (!D::budget::Allows(nowMs, board, slot, bytes->size())) break;   // the lane's egress bound: the next tick asks again
            const uint32_t epoch = s.epoch;
            const coop::net::bulk::Handle h = D::send::SendTo(
                slot, board, 0, bytes, [slot, epoch, id](coop::net::bulk::Handle, const coop::net::bulk::SendStatus&) {
                    Slot& done = g_slots[slot];
                    if (done.epoch == epoch) MarkEnded(done, id);
                });
            s.queue.pop_front();
            if (!h.Valid()) {
                NoteRefusal(static_cast<uint8_t>(slot), "a picture stream the sender could not start");
                continue;
            }
            D::budget::Spend(nowMs, board, slot, bytes->size(), false);   // a repair to one peer: it does not mark the picture busy
            MarkStarted(s, id);
        }
    }
}

void OnPeerLeft(int slot) {
    if (!Valid(slot)) return;
    Slot& s = g_slots[slot];
    if (s.repeats != 0)
        UE_LOGI("custom_picture: slot %d asked again for %u picture(s) it had been sent this session (answered each time)", slot,
                s.repeats);
    s.queue.clear();
    s.flying.clear();
    s.sent.clear();
    s.repeats = 0;
    s.inFlight = 0;
    ++s.epoch;
}

void ClearServed() {
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) OnPeerLeft(slot);
}

size_t ServedQueued(int slot) { return Valid(slot) ? g_slots[slot].queue.size() : 0; }

int ServedInFlight(int slot) { return Valid(slot) ? g_slots[slot].inFlight : 0; }

// ---- the boot selftest ----

namespace {

Id MakeId(uint8_t first, uint8_t last = 0) {
    Id id{};
    id[0] = first;
    id[7] = 0x11;
    id[31] = last;
    return id;
}

}  // namespace

void SelfTest(const std::function<void(bool, const char*)>& check) {
    Clear();
    TakeRefused();
    const Id a = MakeId(1), b = MakeId(2);
    Expected e;
    check(!Admit(PrefixOf(a), 100, e) && !e.set, "a stream with no ask is refused");
    check(Add(a, 1000) == Added::New && Count() == 1, "an ask is held");
    check(Add(a, 1000) == Added::Known, "an id is asked for once");
    Id twin = a;
    twin[31] = 9;   // the same first 8 bytes, another id
    check(Add(twin, 1000) == Added::Collides && Count() == 1, "an id whose first 8 bytes another ask holds is not asked for");
    check(!Admit(PrefixOf(b), 100, e), "a stream whose key is not an ask's is refused");
    check(!Admit(PrefixOf(a), 1001, e) && !e.set, "a stream longer than the host announced is refused");
    check(Admit(PrefixOf(a), 1000, e) && e.set && std::equal(a.begin(), a.end(), e.id) && e.generation == Generation(),
          "a stream the announced size answers the ask, and carries the id it asked for");
    Expected again;
    check(!Admit(PrefixOf(a), 1000, again) && !again.set, "a second stream for the ask is refused: the ask is consumed");
    check(Count() == 1, "a consumed ask is held until its stream ends");
    check(Current(e.generation), "the ask's generation is the current one");
    End(a, e.generation, true);
    check(Count() == 0 && !Admit(PrefixOf(a), 1000, again), "an ended ask is gone and answers nothing");
    check(Add(a, 500) == Added::New, "an id whose ask ended may be asked for again (an evicted picture)");

    // A world change ends every ask and makes what was admitted before it a past generation's.
    check(Admit(PrefixOf(a), 500, e), "an ask answered before the world changes");
    const uint32_t before = e.generation;
    Clear();
    check(Count() == 0 && !Current(before) && Generation() != before, "a world change drops every ask and moves the generation on");
    check(Add(a, 500) == Added::New, "the new world asks again");
    End(a, before, true);
    check(Count() == 1, "the end of a past world's stream ends nothing of this one's");
    Clear();

    // An id the store refused is never asked for again, nor is another id of the same name.
    store::Clear();
    store::Refuse(a);
    check(Add(a, 500) == Added::Refused && Count() == 0, "an id refused for the session is never asked for again");
    check(Add(twin, 500) == Added::Collides && Count() == 0, "an id sharing a refused id's name is not asked for");
    check(Add(b, 500) == Added::New, "an id nothing names is asked for");
    store::Clear();
    Clear();

    for (size_t i = 0; i < kMaxWants; ++i) {
        Id id{};
        id[0] = static_cast<uint8_t>(i);
        id[1] = static_cast<uint8_t>(i >> 8);
        id[2] = 0x7F;
        if (Add(id, 10) != Added::New) {
            check(false, "the table holds kMaxWants asks");
            break;
        }
    }
    Id extra{};
    extra[2] = 0x7E;
    check(Count() == kMaxWants && Add(extra, 10) == Added::Full, "the table holds at most kMaxWants asks");
    Clear();
    check(TakeRefused() >= 4 && TakeRefused() == 0, "the refusals at admit are counted for the tally, once");

    // The transfer line's counts: an ask is counted when it is made, landed or failed when it ends, and not at all when it
    // never left.
    check(CountsNow().asked == 0 && CountsNow().landed == 0, "a world change zeroes the counts");
    check(Add(a, 100) == Added::New && Add(b, 200) == Added::New && CountsNow().asked == 2 && CountsNow().bytesAsked == 300,
          "an ask counts its announced bytes");
    End(a, Generation(), true);
    End(b, Generation(), false);
    check(CountsNow().landed == 1 && CountsNow().failed == 1 && CountsNow().bytesLanded == 100, "an ask ends landed or failed");
    check(Add(twin, 40) == Added::New, "an id of another name is asked for");
    Cancel(twin);
    check(CountsNow().asked == 2 && Count() == 0, "an ask that never left is counted nowhere");
    Clear();

    // The queue of what waits to be asked.
    ClearQueued();
    Queue(a, 100);
    Queue(a, 100);
    Queue(b, 200);
    check(Queued() == 2, "an id waits in the queue once");
    Withdraw(a);
    check(Queued() == 1, "a queued id can be taken back");
    ClearQueued();
    check(Queued() == 0, "a world change empties the queue");

    // The host's answers, from what its cache holds.
    ue_wrap::log::Capture held;   // the refusals below say so on purpose
    ClearServed();
    host::Clear();
    const host::BytesPtr blob = std::make_shared<const coop::net::bulk::Bytes>(coop::net::bulk::Bytes(10, 7));
    OnWant(1, a);
    check(ServedQueued(1) == 0, "a Want for an id the host never announced is refused");
    host::Offer(a, blob);
    OnWant(1, a);
    check(ServedQueued(1) == 1, "a Want for an announced id waits for a stream");
    OnWant(1, a);
    check(ServedQueued(1) == 1, "a second Want while the first is queued is refused");
    {   // the stream starts (the queue's head moves to the flying list), as ServeTick does
        Slot& s = g_slots[1];
        s.queue.pop_front();
        MarkStarted(s, a);
    }
    OnWant(1, a);
    check(ServedQueued(1) == 0 && ServedInFlight(1) == 1, "a Want while the first is in flight is refused");
    MarkEnded(g_slots[1], a);
    OnWant(1, a);
    check(ServedQueued(1) == 1 && g_slots[1].repeats == 1, "a Want after the first stream ended is answered again, and counted");
    OnWant(2, a);
    check(ServedQueued(2) == 1 && ServedQueued(1) == 1 && g_slots[2].repeats == 0, "another slot is answered its own, and its first is no repeat");
    OnWant(0, a);
    OnWant(coop::players::kMaxPeers, a);
    check(ServedQueued(0) == 0, "the host's own slot and a slot past the last are no peer");
    OnPeerLeft(1);
    check(ServedQueued(1) == 0 && ServedInFlight(1) == 0, "a slot that left is owed nothing");
    OnWant(1, a);
    check(ServedQueued(1) == 1 && g_slots[1].repeats == 0, "its successor's first Want for the id is no repeat");
    ClearServed();
    host::Clear();
    for (size_t i = 0; i < kQueuePerSlot; ++i) {
        Id id{};
        id[0] = static_cast<uint8_t>(i);
        id[2] = 0x61;
        host::Offer(id, blob);
        OnWant(1, id);
    }
    check(ServedQueued(1) == kQueuePerSlot, "a slot's queue holds kQueuePerSlot Wants");
    Id beyond{};
    beyond[2] = 0x62;
    host::Offer(beyond, blob);
    OnWant(1, beyond);
    check(ServedQueued(1) == kQueuePerSlot, "a Want past the queue is refused");
    ClearServed();
    host::Clear();
    check(held.Count(ue_wrap::log::Level::Warn) >= 1, "the first refusal of a burst said so");
}

}  // namespace coop::object_content::custom_picture::want

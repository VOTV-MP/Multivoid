// coop/object_content/kinds/custom_picture_want.cpp -- the asks a client has outstanding for custom pictures (see
// coop/object_content/kinds/custom_picture.h). A client is sent a picture only after it asked for that id: the stream's
// admit finds the ask by the stream's key (the id's first 8 bytes) and CONSUMES it, so a stream nobody asked for, and a
// second stream for one ask, never reach the decoder. The Want is Source's shape (RequestFile and DenyFile, inetchannel.h:70
// and :48): MTA's client fetches over HTTP and compares the checksums itself (CResourceFileDownloadManager.cpp:111-125).
//
// One mutex: the game thread writes the table (Add, End, Clear) and the net thread's admit reads and consumes. A world
// change clears the table and bumps a generation; a stream admitted before it is dropped at its apply by the generation.
//
// The client's Wants are paced: ids wait in a queue and go out only while the content policy lets a fetch go (MayFetch) and
// fewer than kMaxOutstanding asks are out. The host's half answers each Want (a repeat only while the same id is queued or on
// its way, and past the first answer for a token), two streams at a time to a slot, from a queue of 32 per slot, under the
// lane's egress budget; a Want it will not answer is DENIED on the wire, so no ask is left waiting.

#include "custom_picture_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"   // the picture drill's red
#include "coop/content_policy/policy.h"
#include "coop/content_policy/transfer_hud.h"
#include "coop/net/session.h"
#include "coop/object_content/kinds/custom_picture.h"   // kKind
#include "coop/object_content/content_detail.h"   // Sess, the budget and SendTo: the lane's own calls
#include "coop/player/slot_count.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <atomic>
#include <chrono>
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

// The rule each refusal at admit says (to the drill's Failed event; the tally keeps its own label, custom_picture.cpp Tick).
constexpr const char* kNoAskRule = "a picture stream no ask of this peer's answers";
constexpr const char* kTooLongRule = "a picture stream longer than the size the host announced for its ask";
constexpr const char* kConsumedRule = "a second picture stream for an ask whose stream was admitted already";

struct Ask {
    uint32_t bytes = 0;         // the host's announced size: a stream may not be longer
    bool     streaming = false; // its stream was admitted: the ask is consumed
};

std::mutex                                   g_mu;
std::unordered_map<Id, Ask, IdHash>          g_asks;
std::unordered_map<Key, Id>                  g_byPrefix;   // the stream's key to the id it asks for
uint32_t                                     g_generation = 1;
std::atomic<uint32_t>                        g_refused{0};
std::atomic<const char*>                     g_lastRule{kNoAskRule};   // the rule of the last refusal at admit, for the drill's event
Counts                                       g_counts;     // under g_mu

struct Queued_ {
    Id       id;
    uint32_t bytes = 0;
};
std::deque<Queued_> g_queue;   // game thread
int64_t g_sendRetryAtMs = 0;    // game thread: steady-clock ms before which a refused send is not tried again (0: no wait)
constexpr int64_t kSendRetryMs = 250;
uint32_t g_wantsSent = 0;      // game thread: the Wants that left this client
uint32_t g_denialsTaken = 0;   // game thread: the host's denials that ended an ask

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
    // The per-session cache is by design: F1's store goes here, one lookup in front of the Want (MTA CPacketHandler.cpp:5279, Source
    // c_te_playerdecal.cpp:175). The store is the game thread's alone: asked before the net thread's lock is taken.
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
    const char* rule = kNoAskRule;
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
        rule = ask.streaming ? kConsumedRule : kTooLongRule;
    }
    if (red::WantcheckOff()) {   // picture_red_wantcheck_off, the red of the hostile=begin arm: a stream no ask names is admitted
        expected.set = true;
        expected.generation = g_generation;
        return true;
    }
    g_lastRule.store(rule, std::memory_order_release);
    g_refused.fetch_add(1, std::memory_order_release);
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

namespace {

// The ask of `id` leaves the table and the counts as if it had never been made, unless its stream was admitted already.
bool EraseUnstarted(const Id& id) {
    std::lock_guard<std::mutex> lk(g_mu);
    const auto it = g_asks.find(id);
    if (it == g_asks.end() || it->second.streaming) return false;
    --g_counts.asked;
    g_counts.bytesAsked -= it->second.bytes;
    g_asks.erase(it);
    g_byPrefix.erase(PrefixOf(id));
    return true;
}

}  // namespace

void Cancel(const Id& id) {
    if (EraseUnstarted(id)) Publish();
}

bool Denied(const Id& id) {
    if (!EraseUnstarted(id)) return false;
    if (g_drillArmed) ++g_denialsTaken;
    Publish();
    Withdraw(id);
    return true;
}

void Clear() {
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_asks.clear();
        g_byPrefix.clear();
        g_counts = Counts{};
        ++g_generation;
    }
    g_sendRetryAtMs = 0;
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

uint32_t TakeRefused() { return g_refused.exchange(0, std::memory_order_acquire); }

const char* LastRefusalRule() { return g_lastRule.load(std::memory_order_acquire); }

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

void ClearQueued() {
    g_queue.clear();
    g_sendRetryAtMs = 0;
}

namespace {

bool SendWant(coop::net::Session& session, const Id& id) {
    coop::net::PictureWantPayload w{};
    std::copy(id.begin(), id.end(), w.id);
    const bool sent = session.SendReliable(coop::net::ReliableKind::PictureWant, &w, sizeof(w));
    if (sent && g_drillArmed) ++g_wantsSent;
    return sent;
}

}  // namespace

void Reask(const Id& id) {
    coop::net::Session* const session = D::Sess();
    if (!session || D::IsHost() || !session->connected()) return;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        const auto it = g_asks.find(id);
        if (it == g_asks.end() || it->second.streaming) return;
    }
    SendWant(*session, id);   // a lost send is the next announce's to repeat
}

void Pump() {
    if (g_queue.empty() || !CP::MayFetch(CP::Kind::Pictures)) return;   // parked until the policy lets a fetch go
    coop::net::Session* const session = D::Sess();
    if (!session || D::IsHost() || !session->connected()) return;
    const auto nowMs = [] {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    };
    if (g_sendRetryAtMs != 0 && nowMs() < g_sendRetryAtMs) return;   // a refused send waits, not an Add/Cancel round every tick
    g_sendRetryAtMs = 0;
    while (!g_queue.empty() && Count() < kMaxOutstanding) {
        const Queued_ next = g_queue.front();
        switch (Add(next.id, next.bytes)) {
        case Added::New: {
            if (!SendWant(*session, next.id)) {
                Cancel(next.id);   // it could not leave: it stays queued, and is tried again after kSendRetryMs
                g_sendRetryAtMs = nowMs() + kSendRetryMs;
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
// while the same id is queued or in flight for the slot. The first answer of an id to a slot is free; a repeat costs a token from
// the slot's bucket (kRepeatBurst, one back every kRepeatRefillMs, refilled in ServeTick) and past it is denied, so one client
// cannot hold the lane's egress. MTA bounds a peer's requests by a rate too (CHTTPD.cpp:40, CConnectHistory: 20 per 10 s).
// Beyond that a repeat is bounded by what bounds every answer: the slot's queue, its two streams and the lane's egress budget.
struct Slot {
    std::deque<Id>                       queue;       // Wants accepted, waiting for a stream
    std::vector<Id>                      flying;      // the ids whose streams are on their way (at most kStreamsPerSlot)
    std::unordered_set<Id, IdHash>       sent;        // ids a stream was started for: a Want for one is a repeat
    uint32_t                             tokens = kRepeatBurst;   // what a repeat costs one of
    std::vector<Id>                      paid;        // the queued ids whose Want cost a token: given back if the Want is then denied
    uint64_t                             refillAt = 0;            // when the next token comes back (0: not running)
    int                                  inFlight = 0;
    uint32_t                             epoch = 0;   // moves on when the slot's occupant leaves: a late stream end is not its successor's
};
Slot g_slots[coop::players::kMaxPeers];

// A denial sent, by reason: the host's own tally, which the selftest reads (the wire is not standing there).
uint32_t g_denied[coop::net::kPictureDenyWhyMax + 1];

// The sent set only tells a repeat from a first answer: it keeps only ids the host still holds bytes for, so it never outgrows
// what the cache can name.
constexpr size_t kSentMax = 4 * host::kCacheMax;

bool Valid(int slot) { return slot >= 1 && slot < coop::players::kMaxPeers; }

// A token back for each kRepeatRefillMs since the last one, up to the burst.
void Refill(Slot& s, uint64_t nowMs) {
    if (s.tokens >= kRepeatBurst) {
        s.refillAt = 0;
        return;
    }
    if (s.refillAt == 0) {
        s.refillAt = nowMs;
        return;
    }
    if (nowMs <= s.refillAt) return;
    const uint64_t back = (nowMs - s.refillAt) / kRepeatRefillMs;
    if (back == 0) return;
    s.tokens = static_cast<uint32_t>(std::min<uint64_t>(kRepeatBurst, s.tokens + back));
    s.refillAt = s.tokens >= kRepeatBurst ? 0 : s.refillAt + back * kRepeatRefillMs;
}

// The picture drill's red (a developer knob, off): the host decides to deny a Want and sends no denial, so the ask stays outstanding.
bool NoDenySent() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::picture_drill_no_deny);
    return s;
}

// The host will not answer this slot's Want: it is told, so its ask ends (Source's INetChannel::DenyFile, inetchannel.h:48).
void Deny(int slot, const Id& id, coop::net::PictureDenyWhy why) {
    ++g_denied[static_cast<size_t>(why)];
    if (NoDenySent()) return;
    coop::net::Session* const session = D::Sess();
    if (!session || !session->connected()) return;
    coop::net::PictureDenyPayload p{};
    std::copy(id.begin(), id.end(), p.id);
    p.why = static_cast<uint8_t>(why);
    session->SendReliableToSlot(static_cast<uint8_t>(slot), coop::net::ReliableKind::PictureDeny, &p, sizeof(p));
}

bool IsQueued(const Slot& s, const Id& id) { return std::find(s.queue.begin(), s.queue.end(), id) != s.queue.end(); }
bool IsFlying(const Slot& s, const Id& id) { return std::find(s.flying.begin(), s.flying.end(), id) != s.flying.end(); }

// A queued repeat the host then cannot answer gives its token back; one whose stream started has been answered.
void Refund(Slot& s, const Id& id) {
    const auto it = std::find(s.paid.begin(), s.paid.end(), id);
    if (it == s.paid.end()) return;
    s.paid.erase(it);
    if (s.tokens < kRepeatBurst) ++s.tokens;
}

void MarkStarted(Slot& s, const Id& id) {
    const auto paid = std::find(s.paid.begin(), s.paid.end(), id);
    if (paid != s.paid.end()) s.paid.erase(paid);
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
        NoteRefusal(from, "a Want for a picture: the host does not announce it now (retired, or never announced)");
        Deny(slot, id, coop::net::PictureDenyWhy::NotAnnounced);
        return;
    }
    Slot& s = g_slots[slot];
    if (IsQueued(s, id) || IsFlying(s, id)) {
        NoteRefusal(from, "a Want for a picture already queued or on its way to this peer");   // its stream answers the first
        return;
    }
    if (s.queue.size() >= kQueuePerSlot) {
        NoteRefusal(from, "a Want past the peer's queue");
        Deny(slot, id, coop::net::PictureDenyWhy::QueueFull);
        return;
    }
    if (s.sent.find(id) != s.sent.end()) {   // asked for again after a stream ended: answered again, for a token
        if (s.tokens == 0) {
            NoteRefusal(from, "a repeat Want past the peer's bucket of repeats");
            Deny(slot, id, coop::net::PictureDenyWhy::Repeat);
            return;
        }
        --s.tokens;
        s.paid.push_back(id);
    }
    s.queue.push_back(id);
}

bool IsServing(const Id& id) {
    for (const Slot& s : g_slots)
        if (IsQueued(s, id) || IsFlying(s, id)) return true;
    return false;
}

void ServeTick(uint64_t nowMs) {
    coop::net::Session* const session = D::Sess();
    if (!session || !D::IsHost()) return;
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        Slot& s = g_slots[slot];
        Refill(s, nowMs);
        while (!s.queue.empty() && s.inFlight < kStreamsPerSlot) {
            const Id id = s.queue.front();
            const host::BytesPtr bytes = host::BytesOf(id);
            if (!bytes) {   // the host forgot it (its cache moved on): nothing to send
                s.queue.pop_front();
                NoteRefusal(static_cast<uint8_t>(slot), "a Want for a picture the host no longer keeps");
                Refund(s, id);
                Deny(slot, id, coop::net::PictureDenyWhy::NoLongerKept);
                continue;
            }
            const D::BoardKey board{kKind, PrefixOf(id)};
            if (!coop::content_budget::Allows(nowMs, D::ItemOf(board), slot, bytes->size())) break;   // the lane's egress bound: the next tick asks again
            const uint32_t epoch = s.epoch;
            const coop::net::bulk::Handle h = D::send::SendTo(
                slot, board, 0, bytes, [slot, epoch, id](coop::net::bulk::Handle, const coop::net::bulk::SendStatus& status) {
                    Slot& done = g_slots[slot];
                    if (done.epoch != epoch) return;   // the slot's occupant left: nobody is owed an end
                    MarkEnded(done, id);
                    // A stream that ended without being delivered tells the ask so, since no other end is on the wire (a deny for an
                    // ask already streaming is dropped by the client).
                    using State = coop::net::bulk::SendState;
                    if (status.state == State::Refused || status.state == State::Cancelled)
                        Deny(slot, id, coop::net::PictureDenyWhy::SendFailed);
                });
            s.queue.pop_front();
            if (!h.Valid()) {
                NoteRefusal(static_cast<uint8_t>(slot), "a picture stream the sender could not start");
                Refund(s, id);
                Deny(slot, id, coop::net::PictureDenyWhy::SendFailed);
                continue;
            }
            coop::content_budget::Spend(nowMs, D::ItemOf(board), slot, bytes->size(), false);   // a repair to one peer: it does not mark the picture busy
            MarkStarted(s, id);
        }
    }
}

void OnPeerLeft(int slot) {
    if (!Valid(slot)) return;
    Slot& s = g_slots[slot];
    s.queue.clear();
    s.flying.clear();
    s.paid.clear();
    s.sent.clear();
    s.tokens = kRepeatBurst;
    s.refillAt = 0;
    s.inFlight = 0;
    ++s.epoch;
}

void ClearServed() {
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) OnPeerLeft(slot);
}

uint32_t WantsSent() { return g_wantsSent; }
uint32_t DenialsTaken() { return g_denialsTaken; }

uint32_t DenialsOwed() {
    uint32_t n = 0;
    for (const uint32_t d : g_denied) n += d;
    return n;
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
    const uint32_t unannounced = g_denied[static_cast<size_t>(coop::net::PictureDenyWhy::NotAnnounced)];
    OnWant(1, a);
    check(ServedQueued(1) == 0 && g_denied[static_cast<size_t>(coop::net::PictureDenyWhy::NotAnnounced)] == unannounced + 1,
          "a Want for an id the host never announced is denied, not queued");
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
    check(ServedQueued(1) == 1 && g_slots[1].tokens == kRepeatBurst - 1, "a Want after the first stream ended is answered again, for a token");
    OnWant(2, a);
    check(ServedQueued(2) == 1 && ServedQueued(1) == 1 && g_slots[2].tokens == kRepeatBurst,
          "another slot is answered its own, and its first is no repeat");
    OnWant(0, a);
    OnWant(coop::players::kMaxPeers, a);
    check(ServedQueued(0) == 0, "the host's own slot and a slot past the last are no peer");
    OnPeerLeft(1);
    check(ServedQueued(1) == 0 && ServedInFlight(1) == 0, "a slot that left is owed nothing");
    OnWant(1, a);
    check(ServedQueued(1) == 1 && g_slots[1].tokens == kRepeatBurst, "its successor's first Want for the id is no repeat");
    ClearServed();
    host::Clear();

    // The bucket of repeats: the first answer is free, each repeat costs a token, the 9th quick repeat is denied, tokens come back.
    host::Offer(a, blob);
    uint32_t repeatDenied = g_denied[static_cast<size_t>(coop::net::PictureDenyWhy::Repeat)];
    {
        Slot& s = g_slots[3];
        OnWant(3, a);
        s.queue.pop_front();
        MarkStarted(s, a);
        MarkEnded(s, a);
        check(s.tokens == kRepeatBurst, "the first answer of an id costs no token");
        for (uint32_t i = 0; i < kRepeatBurst; ++i) {
            OnWant(3, a);
            s.queue.pop_front();
            MarkStarted(s, a);
            MarkEnded(s, a);
        }
        check(s.tokens == 0 && g_denied[static_cast<size_t>(coop::net::PictureDenyWhy::Repeat)] == repeatDenied,
              "a slot's first kRepeatBurst repeats are all answered");
        OnWant(3, a);
        check(ServedQueued(3) == 0 && g_denied[static_cast<size_t>(coop::net::PictureDenyWhy::Repeat)] == repeatDenied + 1,
              "the repeat past the bucket is denied, not queued");
        Refill(s, 5000);
        check(s.tokens == 0, "the bucket's clock starts at the first tick that finds it short");
        Refill(s, 5000 + kRepeatRefillMs - 1);
        check(s.tokens == 0, "a token is not back before kRepeatRefillMs");
        Refill(s, 5000 + kRepeatRefillMs);
        check(s.tokens == 1, "a token is back after kRepeatRefillMs");
        OnWant(3, a);
        check(ServedQueued(3) == 1 && s.tokens == 0, "a repeat is answered again once a token is back");
        check(IsServing(a) && !IsServing(MakeId(200)), "an id a slot's queue names is being served, another is not");
        Refill(s, 5000 + 1000 * kRepeatRefillMs);
        check(s.tokens == kRepeatBurst, "tokens return up to the burst and no further");
        s.queue.pop_front();
        MarkStarted(s, a);   // the earlier repeat's stream starts, as ServeTick does: it leaves `paid` and its token stays spent
        MarkEnded(s, a);
        OnWant(3, a);
        check(s.tokens == kRepeatBurst - 1 && s.paid.size() == 1, "a queued repeat has paid its token");
        Refund(s, a);
        check(s.tokens == kRepeatBurst && s.paid.empty(), "a repeat the host then denies (no longer kept, not started) gets its token back");
        Refund(s, a);
        check(s.tokens == kRepeatBurst, "a token is given back once");
        s.queue.pop_front();
        OnWant(3, a);
        s.queue.pop_front();
        MarkStarted(s, a);
        Refund(s, a);
        check(s.tokens == kRepeatBurst - 1 && s.paid.empty(), "a repeat whose stream started is answered: its token stays spent");
        MarkEnded(s, a);
    }
    ClearServed();
    host::Clear();

    // A denial ends an ask: the outstanding count falls below the cap and Pump asks the next queued id.
    Clear();
    ClearQueued();
    for (size_t i = 0; i < kMaxOutstanding; ++i) {
        Id id = MakeId(static_cast<uint8_t>(40 + i));
        Add(id, 10);
    }
    check(Count() == kMaxOutstanding, "four asks are outstanding: Pump asks no more");
    Queue(MakeId(60), 10);
    check(Denied(MakeId(41)) && Count() == kMaxOutstanding - 1 && Count() < kMaxOutstanding,
          "a denial ends the ask: the outstanding count drops, so Pump sends the next");
    check(!Denied(MakeId(41)) && !Denied(MakeId(99)), "a denial for an id with no ask is not taken");
    Expected streamed;
    check(Admit(PrefixOf(MakeId(42)), 10, streamed) && !Denied(MakeId(42)) && Count() == kMaxOutstanding - 1,
          "a denial for an ask whose stream was admitted is not taken");
    Queue(MakeId(70), 10);
    Add(MakeId(70), 10);
    check(Denied(MakeId(70)) && Queued() == 1, "a denied id leaves the queue and stays askable");
    check(CountsNow().asked == kMaxOutstanding - 1, "a denied ask is counted nowhere");
    Clear();
    ClearQueued();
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
    const uint32_t queueFull = g_denied[static_cast<size_t>(coop::net::PictureDenyWhy::QueueFull)];
    OnWant(1, beyond);
    check(ServedQueued(1) == kQueuePerSlot && g_denied[static_cast<size_t>(coop::net::PictureDenyWhy::QueueFull)] == queueFull + 1,
          "a Want past the queue is denied, not queued");
    ClearServed();
    host::Clear();
    check(held.Count(ue_wrap::log::Level::Warn) >= 1, "the first refusal of a burst said so");
}

}  // namespace coop::object_content::custom_picture::want

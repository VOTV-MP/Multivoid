// coop/items/player_profile_stream.cpp -- see player_profile_stream.h.

#include "coop/items/player_profile_stream.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // the hand-over drill's rows
#include "coop/items/inventory_wire.h"
#include "coop/net/bulk/bulk_send.h"
#include "coop/net/bulk/bulk_types.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/roster_ledger.h"

#include "ue_wrap/core/log.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <utility>

namespace coop::player_profile_stream {
namespace {

namespace B = coop::net::bulk;
using Clock = std::chrono::steady_clock;

constexpr auto kRetryFirst = std::chrono::seconds(1);
constexpr auto kRetryMost  = std::chrono::seconds(30);
constexpr auto kPushAgain  = std::chrono::seconds(1);

coop::net::Session* g_session = nullptr;
Handlers g_handlers;
NewsFn g_newsFn = nullptr;
OutgoingFn g_outgoingFn = nullptr;

// ---- the serial -----------------------------------------------------------------------------------------------

constexpr unsigned kSerialAt = 1;   // meta bytes 1-4

uint32_t SerialOf(const uint8_t (&meta)[B::kMetaBytes]) {
    uint32_t v = 0;
    std::memcpy(&v, meta + kSerialAt, sizeof(v));
    return v;
}

// Whether serial `a` was minted before `b`, across the wrap. 0 is none, older than any.
bool Older(uint32_t a, uint32_t b) {
    if (a == b || b == 0) return false;
    return a == 0 || static_cast<int32_t>(a - b) < 0;
}

uint32_t NextSerial(uint32_t newest) { return newest + 1 != 0 ? newest + 1 : 1; }

// Whether another seat holds `guid` by a later join than `playerNo`'s.
bool LaterJoin(const std::string& guid, uint16_t playerNo, const std::string& otherGuid, uint16_t otherNo) {
    return !guid.empty() && guid == otherGuid && static_cast<int16_t>(otherNo - playerNo) > 0;
}

// Whether a piece of news is to be sent: owed, none of its streams on the way, and past the wait after one that failed,
// a wait that doubles from 1 s to 30 s.
struct NewsLatch {
    bool owed = false;
    bool onWay = false;
    bool said = false;  // a failure of this news was said
    Clock::time_point retryAt{};
    std::chrono::seconds wait = kRetryFirst;

    // A new piece of news: what was known of the last one goes.
    void Owe() {
        *this = NewsLatch{};
        owed = true;
    }
    bool Due(Clock::time_point now) const { return owed && !onWay && now >= retryAt; }
    void Sent() { onWay = true; }
    // True for the first failure of this news, the one that is said.
    bool Ended(bool done, Clock::time_point now) {
        onWay = false;
        if (done) {
            owed = false;
            return false;
        }
        retryAt = now + wait;
        wait = (std::min)(wait * 2, std::chrono::seconds(kRetryMost));
        return !std::exchange(said, true);
    }
};

// The host's hand-overs to each slot's occupant.
struct HandOver {
    uint32_t newest = 0;         // the newest serial minted, 0 for none
    bool covered = true;         // a profile at least as new has been taken
    uint32_t eid = 0;
    std::vector<uint8_t> blob;   // the news, kept while owed
    NewsLatch latch;
    B::Handle handle;
    uint32_t epoch = 0;
    bool olderSaid = false;      // a profile older than `newest` was said
    bool laterSaid = false;      // a profile under a GUID a later join holds was said
};
HandOver g_hand[coop::net::kMaxPeers];

void EndHandOver(int slot) {
    const uint32_t epoch = g_hand[slot].epoch;
    g_hand[slot] = HandOver{};
    g_hand[slot].epoch = epoch + 1;
}

// Client: the newest serial held in memory, and the newest the profile holds.
uint32_t g_heldSerial = 0;
uint32_t g_coveredSerial = 0;

// The client's newest stream and what an end does to it.
class Upload {
public:
    using EndedFn = std::function<void(bool)>;

    // The number a stream carries to its end: one of before the last Forget is not this session's, though the handle's
    // value may come again.
    uint32_t Epoch() const { return epoch_; }
    void Forget() {
        const uint32_t next = epoch_ + 1;
        *this = Upload{};
        epoch_ = next;
    }

    bool OnItsWay(uint64_t of) const { return alive_ && of == hash_; }
    // A failed stream clears the hash, so an ended stream that still names one was applied.
    bool Applied(uint64_t of) const { return !alive_ && of != 0 && of == hash_; }
    bool Due(uint64_t of, Clock::time_point now, Clock::duration cadence) const {
        if (OnItsWay(of)) return false;
        if (of == failedHash_) return now >= retryAt_;
        return of != hash_ || now - sentAt_ >= cadence;
    }

    // `ended` waits for the end of the newest stream, this one or one that replaces it.
    void Began(B::Handle h, uint64_t of, Clock::time_point now, EndedFn ended = {}) {
        if (of != failedHash_) wait_ = kRetryFirst;  // the same one retried keeps its wait
        failedHash_ = 0;
        handle_ = h;
        hash_ = of;
        alive_ = true;
        sentAt_ = now;
        if (ended) ended_.push_back(std::move(ended));
    }

    // False for the end of a replaced stream, which changes nothing. `retryIn` is the wait before a failed hash goes
    // again, zero when the host applied it.
    bool Ended(B::Handle h, bool done, Clock::time_point now, std::chrono::seconds& retryIn) {
        if (!(h == handle_)) return false;
        alive_ = false;
        retryIn = std::chrono::seconds(0);
        if (done) {
            wait_ = kRetryFirst;
            return true;
        }
        failedHash_ = hash_;
        hash_ = 0;
        retryIn = wait_;
        retryAt_ = now + wait_;
        wait_ = (std::min)(wait_ * 2, std::chrono::seconds(kRetryMost));
        return true;
    }

    // Those who waited, handed out once.
    std::vector<EndedFn> TakeEnded() { return std::exchange(ended_, {}); }

private:
    B::Handle handle_;
    uint64_t hash_ = 0;  // of the newest stream; 0 once it failed
    bool alive_ = false;
    Clock::time_point sentAt_{};
    uint64_t failedHash_ = 0;
    Clock::time_point retryAt_{};
    std::chrono::seconds wait_ = kRetryFirst;
    std::vector<EndedFn> ended_;
    uint32_t epoch_ = 0;
};
Upload g_upload;

// The host's push to each slot.
struct Push {
    B::Handle handle;
    bool alive = false;
    bool applied = false;
    Clock::time_point retryAt{};
    uint32_t epoch = 0;
};
Push g_push[coop::net::kMaxPeers];
bool g_endedSaid[coop::net::kMaxPeers] = {};  // a stream from the slot that ended without its apply was said

// Host: a guest's profile arrived. Dropped, and answered as taken, when the slot's newest hand-over is newer than it:
// a later one covers it.
bool TakeFromGuest(int slot, uint32_t serial, Arrived& arrived) {
    if (slot < 1 || slot >= coop::net::kMaxPeers || !g_handlers.fromGuest) return false;
    HandOver& h = g_hand[slot];
    if (GuidHeldByNewerJoin(slot)) {
        if (!h.laterSaid) {
            h.laterSaid = true;
            UE_LOGW("player_profile_stream: a profile from slot %d is refused -- a later join holds its identity", slot);
        }
        return false;
    }
    static const bool redStores = coop::config::ResolveFlag(::coop::config_registry::rows::pack_stale_ok);
    if (Older(serial, h.newest) && !redStores) {
        if (!h.olderSaid) {
            h.olderSaid = true;
            UE_LOGI("player_profile_stream: slot %d's profile is older than hand-over %u and is not stored", slot,
                    h.newest);
        }
        return true;
    }
    if (!g_handlers.fromGuest(static_cast<uint8_t>(slot), arrived)) return false;
    if (!h.covered && !Older(serial, h.newest)) {
        h.covered = true;
        UE_LOGI("pack_handover: covered eid=%u serial=%u (slot %d)", h.eid, h.newest, slot);
    }
    return true;
}

// Client: the host's news of a hand-over.
bool TakeNews(uint32_t serial, Arrived& arrived) {
    if (!Older(g_heldSerial, serial)) return true;
    if (!g_newsFn || !g_newsFn(serial, arrived)) return false;
    g_heldSerial = serial;
    return true;
}

class ProfileSink final : public B::Sink {
public:
    // Net thread: meta byte 0 is the host's count of emptied containers, bytes 1-4 a hand-over's serial, the rest zero.
    B::Reason AdmitBegin(const B::StreamRef& ref) override {
        for (unsigned i = kSerialAt + sizeof(uint32_t); i < B::kMetaBytes; ++i)
            if (ref.meta[i] != 0) return B::Reason::SinkRefused;
        return B::kAdmitted;
    }

    // Worker thread: the whole parse, the current version only.
    B::Result Validate(const B::StreamRef&, const B::Bytes& raw) override {
        auto arrived = std::make_shared<Arrived>();
        if (!coop::inventory_wire::Deserialize(raw, arrived->profile)) return {};
        arrived->bytes = raw;
        return B::Result{true, std::move(arrived), false};
    }

    bool Apply(const B::StreamRef& ref, B::Result& result) override {
        Arrived* const arrived = static_cast<Arrived*>(result.data.get());
        if (!arrived || !g_session) return false;
        const uint32_t serial = SerialOf(ref.meta);
        if (g_session->role() == coop::net::Role::Host) return TakeFromGuest(ref.slot, serial, *arrived);
        // News of a hand-over goes its own way, before anything of the join's apply is touched.
        if (serial != 0) return TakeNews(serial, *arrived);
        return g_handlers.fromHost && g_handlers.fromHost(*arrived, ref.meta[0]);
    }

    void Aborted(const B::StreamRef& ref, B::Reason why, B::Result*) override {
        if (ref.slot < 0 || ref.slot >= coop::net::kMaxPeers || g_endedSaid[ref.slot]) return;
        g_endedSaid[ref.slot] = true;
        UE_LOGI("player_profile_stream: a profile from slot %d ended without its apply: %s", ref.slot, B::ReasonName(why));
    }
};
ProfileSink g_sink;

B::Handle Send(int slot, std::vector<uint8_t> blob, uint8_t emptied, uint32_t serial,
               std::function<void(B::Handle, const B::SendStatus&)> onEnd, uint16_t kind = 0) {
    uint8_t meta[B::kMetaBytes] = {};
    meta[0] = emptied;
    std::memcpy(meta + kSerialAt, &serial, sizeof(serial));
    B::SendOptions opts;
    // A connection's newest profile replaces one not begun; news (kind 1) replaces only news.
    opts.coalesceKey = B::CoalesceKey::Of(kind, 0);
    opts.onEnd = std::move(onEnd);
    return B::Send(slot, B::kTypeProfile, meta, std::make_shared<const B::Bytes>(std::move(blob)), opts);
}

void OnUploadEnd(uint32_t epoch, B::Handle handle, const B::SendStatus& st) {
    const bool done = st.state == B::SendState::Done;
    std::chrono::seconds retryIn{};
    if (epoch != g_upload.Epoch() || !g_upload.Ended(handle, done, Clock::now(), retryIn)) return;
    if (!done)
        UE_LOGW("player_profile_stream: the profile did not reach the host (%s) -- the same one again in %lld s",
                B::ReasonName(st.reason), static_cast<long long>(retryIn.count()));
    for (const auto& fn : g_upload.TakeEnded()) fn(done);
}

// One profile to the host, carrying `serial`.
bool SendUpload(std::vector<uint8_t> blob, uint64_t hash, uint32_t serial, std::function<void(bool)> ended) {
    const uint32_t epoch = g_upload.Epoch();
    const B::Handle handle = Send(0, std::move(blob), 0, serial, [epoch](B::Handle h, const B::SendStatus& st) {
        OnUploadEnd(epoch, h, st);
    });
    if (!handle.Valid()) return false;
    g_upload.Began(handle, hash, Clock::now(), std::move(ended));
    return true;
}

// [dev] pack_hold_profile: the last profile that went, to go once more as it was.
struct LastSent {
    std::vector<uint8_t> blob;
    uint64_t hash = 0;
    uint32_t serial = 0;
};
LastSent g_lastSent;

void SendOwedNews(int slot) {
    HandOver& h = g_hand[slot];
    const uint32_t epoch = h.epoch;
    // [dev] the newslost arm: the first sends answer as one that could not be queued.
    static long s_fail = coop::config::ResolveInt(::coop::config_registry::rows::pack_news_fail);
    B::Handle handle;
    if (s_fail > 0) {
        --s_fail;
    } else {
        handle = Send(slot, h.blob, 0, h.newest, [slot, epoch](B::Handle ended, const B::SendStatus& st) {
            HandOver& owed = g_hand[slot];
            if (epoch != owed.epoch || !(ended == owed.handle)) return;
            const bool done = st.state == B::SendState::Done;
            const bool say = owed.latch.Ended(done, Clock::now());
            if (done) owed.blob = {};
            else if (say)
                UE_LOGW("player_profile_stream: slot %d did not take hand-over %u (%s) -- sent again", slot, owed.newest,
                        B::ReasonName(st.reason));
        }, /*kind=*/1);
    }
    if (!handle.Valid()) {
        if (h.latch.Ended(false, Clock::now()))
            UE_LOGW("player_profile_stream: no stream for slot %d's hand-over %u -- sent again", slot, h.newest);
        return;
    }
    h.handle = handle;
    h.latch.Sent();
    UE_LOGI("pack_handover: news sent eid=%u serial=%u (slot %d, %zu bytes)", h.eid, h.newest, slot, h.blob.size());
}

}  // namespace

void Install(coop::net::Session* session, const Handlers& handlers) {
    g_session = session;
    g_handlers = handlers;
    B::TypeSpec spec;
    spec.type = B::kTypeProfile;
    spec.maxBytes = static_cast<uint32_t>(coop::inventory_wire::kMaxProfileBytes);
    spec.maxRawBytes = static_cast<uint32_t>(coop::inventory_wire::kMaxProfileBytes);
    spec.allowDeflate = true;
    spec.directions = B::kHostToClient | B::kClientToHost;
    spec.emptyAllowed = false;
    spec.preWorld = true;  // the host's push lands while the joiner is still at the menu
    spec.priority = 1;     // behind the world save
    spec.sink = &g_sink;
    if (!B::RegisterType(spec)) UE_LOGE("player_profile_stream: the profile type did not register -- no profile can cross");
}

bool Due(uint64_t hash, Clock::duration cadence) { return g_upload.Due(hash, Clock::now(), cadence); }

bool Applied(uint64_t hash) { return g_upload.Applied(hash); }

bool SendToHost(std::vector<uint8_t> blob, uint64_t hash, std::function<void(bool)> ended) {
    static const bool s_keeps = coop::config::ResolveFlag(::coop::config_registry::rows::pack_hold_profile);
    if (s_keeps) g_lastSent = LastSent{blob, hash, g_coveredSerial};
    return SendUpload(std::move(blob), hash, g_coveredSerial, std::move(ended));
}

bool ResendLast(std::function<void(bool done, uint32_t serial)> ended) {
    if (g_lastSent.blob.empty()) return false;
    LastSent last = std::exchange(g_lastSent, LastSent{});
    return SendUpload(std::move(last.blob), last.hash, last.serial,
                      [serial = last.serial, ended = std::move(ended)](bool done) { ended(done, serial); });
}

bool PushOwed(int slot) {
    if (slot < 1 || slot >= coop::net::kMaxPeers) return false;
    const Push& p = g_push[slot];
    return !p.alive && !p.applied && Clock::now() >= p.retryAt;
}

bool PushToSlot(int slot, std::vector<uint8_t> blob, uint8_t emptied, std::function<void()> applied) {
    if (slot < 1 || slot >= coop::net::kMaxPeers) return false;
    EndHandOver(slot);  // a joining guest has filed none
    const uint32_t epoch = g_push[slot].epoch;
    const B::Handle handle = Send(slot, std::move(blob), emptied, 0,
                                  [slot, epoch, applied = std::move(applied)](B::Handle h, const B::SendStatus& st) {
        Push& p = g_push[slot];
        if (epoch != p.epoch || !(h == p.handle)) return;
        p.alive = false;
        if (st.state == B::SendState::Done) {
            p.applied = true;
            if (applied) applied();
            return;
        }
        p.retryAt = Clock::now() + kPushAgain;
        UE_LOGW("player_profile_stream: slot %d did not take its profile (%s) -- pushed again", slot,
                B::ReasonName(st.reason));
    });
    if (!handle.Valid()) return false;
    g_push[slot].handle = handle;
    g_push[slot].alive = true;
    return true;
}

bool GuidHeldByNewerJoin(int slot) {
    const coop::roster_ledger::Row& mine = coop::roster_ledger::Get(slot);
    for (int other = 1; other < coop::net::kMaxPeers; ++other) {
        if (other == slot) continue;
        const coop::roster_ledger::Row& row = coop::roster_ledger::Get(other);
        if (row.occupied() && LaterJoin(mine.guid, mine.playerNo, row.guid, row.playerNo)) return true;
    }
    return false;
}

void SetNewsHandler(NewsFn fn) { g_newsFn = fn; }
void SetOutgoingFn(OutgoingFn fn) { g_outgoingFn = fn; }
bool CompleteOutgoing(ue_wrap::inventory::PlayerInventory& items) { return !g_outgoingFn || g_outgoingFn(items); }

void Cover(uint32_t serial) {
    if (Older(g_coveredSerial, serial)) g_coveredSerial = serial;
}

uint32_t SendNews(int slot, uint32_t eid, std::vector<uint8_t> blob) {
    if (slot < 1 || slot >= coop::net::kMaxPeers) return 0;
    HandOver& h = g_hand[slot];
    h.newest = NextSerial(h.newest);
    h.covered = false;
    h.eid = eid;
    h.blob = std::move(blob);
    h.latch.Owe();
    h.handle = {};
    h.olderSaid = false;
    SendOwedNews(slot);
    return h.newest;
}

bool Uncovered(int slot) { return slot >= 1 && slot < coop::net::kMaxPeers && !g_hand[slot].covered; }

void Tick() {
    const Clock::time_point now = Clock::now();
    for (int slot = 1; slot < coop::net::kMaxPeers; ++slot)
        if (g_hand[slot].latch.Due(now)) SendOwedNews(slot);
}

void OnDisconnectForSlot(int slot) {
    if (slot < 0 || slot >= coop::net::kMaxPeers) return;
    const uint32_t epoch = g_push[slot].epoch;
    g_push[slot] = Push{};
    g_push[slot].epoch = epoch + 1;
    g_endedSaid[slot] = false;
    EndHandOver(slot);
}

void OnDisconnect() {
    g_upload.Forget();
    g_lastSent = LastSent{};
    g_heldSerial = 0;
    g_coveredSerial = 0;
    for (int slot = 0; slot < coop::net::kMaxPeers; ++slot) OnDisconnectForSlot(slot);
}

bool RunSelftest() {
    int fails = 0;
    const auto check = [&fails](bool ok, const char* what) {
        if (ok) return;
        ++fails;
        UE_LOGE("player_profile_stream[selftest]: FAIL: %s", what);
    };
    // A latch of its own: the live one is not touched.
    const Clock::time_point t0{};
    const auto cadence = std::chrono::seconds(30);
    const B::Handle first{1}, second{2};
    std::chrono::seconds retryIn{};
    Upload u;
    u.Began(first, 10, t0);
    u.Began(second, 20, t0);
    check(!u.Due(20, t0, cadence), "the one on its way is not sent again");
    check(u.Due(30, t0, cadence), "a new one is due at once");
    check(!u.Ended(first, false, t0, retryIn) && u.OnItsWay(20), "a replaced stream's end changes nothing");
    check(u.Ended(second, false, t0, retryIn) && !u.OnItsWay(20) && retryIn == std::chrono::seconds(1),
          "the newest stream's failed end frees the latch");
    check(!u.Due(20, t0, cadence) && u.Due(20, t0 + std::chrono::seconds(1), cadence), "a failed one waits a second");
    u.Began(first, 20, t0);
    check(u.Ended(first, false, t0, retryIn) && retryIn == std::chrono::seconds(2), "the wait doubles for the same one");
    u.Began(second, 20, t0);
    check(u.Ended(second, true, t0, retryIn) && !u.Due(20, t0 + std::chrono::seconds(29), cadence) &&
              u.Due(20, t0 + cadence, cadence),
          "an applied one goes again after the cadence");

    check(Older(1, 2) && !Older(2, 2) && !Older(3, 2), "an older serial is older, an equal and a newer one are not");
    check(Older(0, 1) && !Older(0, 0) && !Older(1, 0), "no serial is older than any, and nothing is older than none");
    check(Older(0xFFFFFFFFu, 1) && !Older(1, 0xFFFFFFFFu), "the order holds across the wrap");
    check(NextSerial(0) == 1 && NextSerial(1) == 2 && NextSerial(0xFFFFFFFFu) == 1, "serials start at 1 and skip 0");
    NewsLatch n;
    n.Owe();
    check(n.Due(t0), "owed news is due");
    n.Sent();
    check(!n.Due(t0 + std::chrono::seconds(30)), "news on its way is not sent again");
    check(n.Ended(false, t0), "the first failure of a piece of news is said");
    check(!n.Due(t0) && n.Due(t0 + std::chrono::seconds(1)), "news a stream did not deliver goes again a second later");
    n.Sent();
    check(!n.Ended(false, t0), "the next failures of it are not");
    check(!n.Due(t0 + std::chrono::seconds(1)) && n.Due(t0 + std::chrono::seconds(2)), "the wait after a failure doubles");
    for (int i = 0; i < 6; ++i) {
        n.Sent();
        n.Ended(false, t0);
    }
    check(!n.Due(t0 + std::chrono::seconds(29)) && n.Due(t0 + std::chrono::seconds(30)), "the wait stops at 30 s");
    n.Sent();
    n.Ended(true, t0);
    check(!n.Due(t0 + std::chrono::seconds(30)), "delivered news is never sent again");
    const std::string guid(32, 'a'), other(32, 'b');
    check(LaterJoin(guid, 2, guid, 3) && !LaterJoin(guid, 3, guid, 2) && !LaterJoin(guid, 2, other, 3) &&
              !LaterJoin(std::string(), 2, std::string(), 3),
          "one identity in two seats belongs to the later join");
    if (fails == 0) UE_LOGI("player_profile_stream[selftest]: ALL PASS");
    return fails == 0;
}

}  // namespace coop::player_profile_stream

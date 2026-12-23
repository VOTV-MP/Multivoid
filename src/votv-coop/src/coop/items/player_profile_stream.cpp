// coop/items/player_profile_stream.cpp -- see player_profile_stream.h.

#include "coop/items/player_profile_stream.h"

#include "coop/items/inventory_wire.h"
#include "coop/net/bulk/bulk_send.h"
#include "coop/net/bulk/bulk_types.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"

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

// The client's newest stream and what an end does to it. `epoch` rises with each forgetting: a handle's value restarts
// with the session.
struct Upload {
    B::Handle handle;
    uint64_t hash = 0;          // of the newest stream; 0 once it failed
    bool alive = false;
    Clock::time_point sentAt{};
    uint64_t failedHash = 0;
    Clock::time_point retryAt{};
    std::chrono::seconds wait = kRetryFirst;
    std::vector<std::function<void(bool)>> ended;
    uint32_t epoch = 0;

    bool Due(uint64_t of, Clock::time_point now, Clock::duration cadence) const {
        if (alive && of == hash) return false;
        if (of == failedHash) return now >= retryAt;
        return of != hash || now - sentAt >= cadence;
    }

    void Began(B::Handle h, uint64_t of, Clock::time_point now) {
        if (of != failedHash) wait = kRetryFirst;  // the same one retried keeps its wait
        failedHash = 0;
        handle = h;
        hash = of;
        alive = true;
        sentAt = now;
    }

    // False for the end of a replaced stream, which changes nothing. `retryIn` is the wait before a failed hash goes
    // again, zero when the host applied it.
    bool Ended(B::Handle h, bool done, Clock::time_point now, std::chrono::seconds& retryIn) {
        if (!(h == handle)) return false;
        alive = false;
        retryIn = std::chrono::seconds(0);
        if (done) {
            wait = kRetryFirst;
            return true;
        }
        failedHash = hash;
        hash = 0;
        retryIn = wait;
        retryAt = now + wait;
        wait = (std::min)(wait * 2, std::chrono::seconds(kRetryMost));
        return true;
    }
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

class ProfileSink final : public B::Sink {
public:
    // Net thread: meta byte 0 is the host's count of emptied containers, every other byte zero.
    B::Reason AdmitBegin(const B::StreamRef& ref) override {
        for (unsigned i = 1; i < B::kMetaBytes; ++i)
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
        if (g_session->role() == coop::net::Role::Host)
            return ref.slot >= 1 && ref.slot < coop::net::kMaxPeers && g_handlers.fromGuest &&
                   g_handlers.fromGuest(static_cast<uint8_t>(ref.slot), *arrived);
        return g_handlers.fromHost && g_handlers.fromHost(*arrived, ref.meta[0]);
    }

    void Aborted(const B::StreamRef& ref, B::Reason why, B::Result*) override {
        if (ref.slot < 0 || ref.slot >= coop::net::kMaxPeers || g_endedSaid[ref.slot]) return;
        g_endedSaid[ref.slot] = true;
        UE_LOGI("player_profile_stream: a profile from slot %d ended without its apply: %s", ref.slot, B::ReasonName(why));
    }
};
ProfileSink g_sink;

B::Handle Send(int slot, std::vector<uint8_t> blob, uint8_t emptied,
               std::function<void(B::Handle, const B::SendStatus&)> onEnd) {
    uint8_t meta[B::kMetaBytes] = {};
    meta[0] = emptied;
    B::SendOptions opts;
    opts.coalesceKey = B::CoalesceKey::Of(0, 0);  // a connection's newest profile replaces one not begun
    opts.onEnd = std::move(onEnd);
    return B::Send(slot, B::kTypeProfile, meta, std::make_shared<const B::Bytes>(std::move(blob)), opts);
}

void OnUploadEnd(uint32_t epoch, B::Handle handle, const B::SendStatus& st) {
    const bool done = st.state == B::SendState::Done;
    std::chrono::seconds retryIn{};
    if (epoch != g_upload.epoch || !g_upload.Ended(handle, done, Clock::now(), retryIn)) return;
    if (!done)
        UE_LOGW("player_profile_stream: the profile did not reach the host (%s) -- the same one again in %lld s",
                B::ReasonName(st.reason), static_cast<long long>(retryIn.count()));
    std::vector<std::function<void(bool)>> ended;
    ended.swap(g_upload.ended);
    for (const auto& fn : ended) fn(done);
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

// A failed stream clears the hash, so an ended stream that still names one was applied.
bool Applied(uint64_t hash) { return !g_upload.alive && hash != 0 && g_upload.hash == hash; }

bool SendToHost(std::vector<uint8_t> blob, uint64_t hash, std::function<void(bool)> ended) {
    const uint32_t epoch = g_upload.epoch;
    const B::Handle handle = Send(0, std::move(blob), 0, [epoch](B::Handle h, const B::SendStatus& st) {
        OnUploadEnd(epoch, h, st);
    });
    if (!handle.Valid()) return false;
    g_upload.Began(handle, hash, Clock::now());
    if (ended) g_upload.ended.push_back(std::move(ended));
    return true;
}

bool PushOwed(int slot) {
    if (slot < 1 || slot >= coop::net::kMaxPeers) return false;
    const Push& p = g_push[slot];
    return !p.alive && !p.applied && Clock::now() >= p.retryAt;
}

bool PushToSlot(int slot, std::vector<uint8_t> blob, uint8_t emptied, std::function<void()> applied) {
    if (slot < 1 || slot >= coop::net::kMaxPeers) return false;
    const uint32_t epoch = g_push[slot].epoch;
    const B::Handle handle = Send(slot, std::move(blob), emptied,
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

void OnDisconnectForSlot(int slot) {
    if (slot < 0 || slot >= coop::net::kMaxPeers) return;
    const uint32_t epoch = g_push[slot].epoch;
    g_push[slot] = Push{};
    g_push[slot].epoch = epoch + 1;
    g_endedSaid[slot] = false;
}

void OnDisconnect() {
    const uint32_t epoch = g_upload.epoch;
    g_upload = Upload{};
    g_upload.epoch = epoch + 1;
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
    check(!u.Ended(first, false, t0, retryIn) && u.alive && u.hash == 20, "a replaced stream's end changes nothing");
    check(u.Ended(second, false, t0, retryIn) && !u.alive && retryIn == std::chrono::seconds(1),
          "the newest stream's failed end frees the latch");
    check(!u.Due(20, t0, cadence) && u.Due(20, t0 + std::chrono::seconds(1), cadence), "a failed one waits a second");
    u.Began(first, 20, t0);
    check(u.Ended(first, false, t0, retryIn) && retryIn == std::chrono::seconds(2), "the wait doubles for the same one");
    u.Began(second, 20, t0);
    check(u.Ended(second, true, t0, retryIn) && !u.Due(20, t0 + std::chrono::seconds(29), cadence) &&
              u.Due(20, t0 + cadence, cadence),
          "an applied one goes again after the cadence");
    if (fails == 0) UE_LOGI("player_profile_stream[selftest]: ALL PASS");
    return fails == 0;
}

}  // namespace coop::player_profile_stream

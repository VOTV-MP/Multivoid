// coop/items/player_profile_stream.cpp -- see player_profile_stream.h.

#include "player_profile_stream.h"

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

// The client's newest stream. `epoch` rises with each forgetting: a handle's value restarts with the session.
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

// The end of any stream but the newest is a replaced one's: nothing.
void OnUploadEnd(uint32_t epoch, B::Handle handle, const B::SendStatus& st) {
    if (epoch != g_upload.epoch || !(handle == g_upload.handle)) return;
    g_upload.alive = false;
    if (st.state == B::SendState::Done) {
        g_upload.wait = kRetryFirst;
    } else {
        g_upload.failedHash = g_upload.hash;
        g_upload.hash = 0;
        g_upload.retryAt = Clock::now() + g_upload.wait;
        UE_LOGW("player_profile_stream: the profile did not reach the host (%s) -- the same one again in %lld s",
                B::ReasonName(st.reason), static_cast<long long>(g_upload.wait.count()));
        g_upload.wait = (std::min)(g_upload.wait * 2, std::chrono::seconds(kRetryMost));
    }
    std::vector<std::function<void(bool)>> ended;
    ended.swap(g_upload.ended);
    for (const auto& fn : ended) fn(st.state == B::SendState::Done);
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

bool Due(uint64_t hash, Clock::duration cadence) {
    const Clock::time_point now = Clock::now();
    if (g_upload.alive && hash == g_upload.hash) return false;
    if (hash == g_upload.failedHash) return now >= g_upload.retryAt;
    return hash != g_upload.hash || now - g_upload.sentAt >= cadence;
}

bool SendToHost(std::vector<uint8_t> blob, uint64_t hash, std::function<void(bool)> ended) {
    const uint32_t epoch = g_upload.epoch;
    const B::Handle handle = Send(0, std::move(blob), 0, [epoch](B::Handle h, const B::SendStatus& st) {
        OnUploadEnd(epoch, h, st);
    });
    if (!handle.Valid()) return false;
    if (hash != g_upload.failedHash) g_upload.wait = kRetryFirst;  // the same one retried keeps its wait
    g_upload.failedHash = 0;
    g_upload.handle = handle;
    g_upload.hash = hash;
    g_upload.alive = true;
    g_upload.sentAt = Clock::now();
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
}

void OnDisconnect() {
    const uint32_t epoch = g_upload.epoch;
    g_upload = Upload{};
    g_upload.epoch = epoch + 1;
    for (int slot = 0; slot < coop::net::kMaxPeers; ++slot) OnDisconnectForSlot(slot);
}

}  // namespace coop::player_profile_stream

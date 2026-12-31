// coop/object_content/content_send.cpp -- this peer's side of a write (see content_detail.h): the debounce after the last
// stroke, the settle after it, the capture, and the stream of the picture to the host. The host's own picture is not
// streamed to itself: it is applied where it was drawn, numbered, and its fan-out queued. Game thread.

#include "coop/object_content/content_detail.h"

#include "coop/net/bulk/picture_type.h"
#include "coop/net/net_clock.h"
#include "coop/object_content/content_dev.h"
#include "ue_wrap/core/log.h"

#include <unordered_set>
#include <utility>

namespace coop::object_content {
namespace detail::send {
namespace {

struct Armed {
    BoardKey b;
    uint64_t dueMs = 0;
    int      framesLeft = -1;  // -1: the debounce has not ended; then the frames the settle still waits
    bool     retried = false;  // the capture failed once and is being tried again: a second failure ends the write
};
std::vector<Armed> g_armed;                                         // a few at most: one per board this peer is writing
std::unordered_set<BoardKey, BoardKeyHash> g_inFlight;              // pictures on their way to the host

void Tell(const Adapter* a, Key key, bool applied) {
    if (a && a->hooks.onSendEnd) a->hooks.onSendEnd(key, applied);
}

// The settle is over: the object's picture is read and goes to the host. False: the capture gave nothing and is to be tried once
// more next tick (`retried` says it was): the write is not told as ended, so the kind keeps what it holds for it.
bool Finish(BoardKey b, uint64_t nowMs, bool retried) {
    const Adapter* const a = Find(b.kind);
    void* const obj = a ? a->resolve(b.key) : nullptr;
    B::Bytes bytes;
    if (!obj || !a->capture(obj, bytes) || bytes.empty()) {
        if (!retried) return false;
        UE_LOGW("object_content: the picture of kind %u was not read back twice (no object, or the capture gave nothing) -- nothing sent",
                static_cast<unsigned>(b.kind));
        Tell(a, b.key, false);
        return true;
    }
    dev::Event captured(dev::Seen::Captured, b.kind, b.key);
    captured.bytes = bytes.data();
    captured.len = bytes.size();
    dev::Note(captured);
    // A kind that knows what its object held when the canvas opened: a read with no stroke is not a write.
    if (a->hooks.unchangedSinceOpen && a->hooks.unchangedSinceOpen(b.key, bytes)) {
        dev::Note(dev::Event(dev::Seen::NoInk, b.kind, b.key));
        Tell(a, b.key, true);
        return true;
    }
    // The drill's knob on a client (never set in play): the picture sent has its image data in two chunks.
    if (!IsHost() && dev::Red().relayRaw) bytes = dev::SplitIdat(bytes);
    B::BytesPtr picture = std::make_shared<const B::Bytes>(std::move(bytes));
    if (IsHost()) {
        // The host is its own judge: its picture is the board, numbered, and the fan-out of it is owed to every peer.
        const uint32_t rev = state::Bump(b);
        state::Cache(b, picture, rev, nowMs);
        state::MarkChanged(b, -1);
        dev::Event applied(dev::Seen::Applied, b.kind, b.key, 0, rev);
        applied.bytes = picture->data();
        applied.len = picture->size();
        dev::Note(applied);
        dev::Note(dev::Event(dev::Seen::SendEnded, b.kind, b.key, 0, rev, 1));
        Tell(a, b.key, true);
        return true;
    }
    g_inFlight.insert(b);
    const B::Handle h = SendTo(0, b, 0, std::move(picture), [b](B::Handle, const B::SendStatus& st) {
        g_inFlight.erase(b);
        const bool done = st.state == B::SendState::Done;
        dev::Note(dev::Event(dev::Seen::SendEnded, b.kind, b.key, -1, 0, done ? 1u : 0u));
        Tell(Find(b.kind), b.key, done);
    });
    if (!h.Valid()) {
        g_inFlight.erase(b);
        Tell(a, b.key, false);
    }
    return true;
}

}  // namespace

B::Handle SendTo(int slot, BoardKey b, uint32_t rev, B::BytesPtr bytes,
                 std::function<void(B::Handle, const B::SendStatus&)> onEnd) {
    B::PictureMeta m;
    m.key = b.key;
    m.kind = b.kind;
    m.revision = rev;
    uint8_t meta[B::kMetaBytes];
    B::EncodePictureMeta(m, meta);
    B::SendOptions opts;
    opts.onEnd = std::move(onEnd);
    opts.coalesceKey = B::CoalesceKey::Of(b.kind, b.key);
    return B::Send(slot, B::kTypePicture, meta, std::move(bytes), opts);
}

void Tick(uint64_t nowMs) {
    for (size_t i = 0; i < g_armed.size();) {
        Armed& a = g_armed[i];
        // A picture of the board is still on its way: the next one waits for its End, so the host's answer to the
        // first never meets a second behind it.
        if (g_inFlight.count(a.b) != 0) {
            ++i;
            continue;
        }
        if (a.framesLeft < 0) {
            if (nowMs >= a.dueMs) a.framesLeft = kSettleFrames;
            ++i;
            continue;
        }
        if (a.framesLeft > 0) {
            --a.framesLeft;
            ++i;
            continue;
        }
        const Adapter* const kind = Find(a.b.kind);
        if (kind && kind->hooks.writeWaits && kind->hooks.writeWaits(a.b.key)) {
            ++i;
            continue;
        }
        const BoardKey fired = a.b;
        const bool retried = a.retried;
        g_armed.erase(g_armed.begin() + static_cast<std::ptrdiff_t>(i));  // before Finish: its hook may arm again
        // A capture that gave nothing is tried once more on the next tick, the write still armed (so the kind keeps its claim).
        if (!Finish(fired, nowMs, retried)) g_armed.push_back(Armed{fired, 0, 1, true});
    }
}

void Clear() {
    g_armed.clear();
    g_inFlight.clear();
}

}  // namespace detail::send

void ArmWrite(Kind kind, Key key, bool immediate) {
    const detail::BoardKey b{kind, key};
    const uint64_t due = coop::net::NowMs() + (immediate ? 0 : kDebounceMs);
    for (detail::send::Armed& a : detail::send::g_armed) {
        if (!(a.b == b)) continue;
        a.dueMs = due;
        a.framesLeft = -1;
        a.retried = false;
        return;
    }
    detail::send::g_armed.push_back(detail::send::Armed{b, due, -1});
}

void CancelWrite(Kind kind, Key key) {
    const detail::BoardKey b{kind, key};
    auto& armed = detail::send::g_armed;
    for (size_t i = 0; i < armed.size(); ++i) {
        if (!(armed[i].b == b)) continue;
        armed.erase(armed.begin() + static_cast<std::ptrdiff_t>(i));
        return;
    }
}

bool WriteBusy(Kind kind, Key key) {
    const detail::BoardKey b{kind, key};
    if (detail::send::g_inFlight.count(b) != 0) return true;
    for (const detail::send::Armed& a : detail::send::g_armed)
        if (a.b == b) return true;
    return false;
}

}  // namespace coop::object_content

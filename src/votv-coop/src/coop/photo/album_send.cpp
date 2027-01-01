// coop/photo/album_send.cpp -- see album_send.h.

#include "album_send.h"

#include "album_ledger.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/bulk/bulk_send.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/slot_count.h"  // kMaxPeers
#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/photo_album.h"

#include <atomic>
#include <cstring>
#include <memory>

namespace coop::album_send {
namespace {

namespace B = coop::net::bulk;
namespace L = coop::album_ledger;
namespace PA = ue_wrap::photo_album;

// The wait before a stream that ended busy or refused by the transport is tried again.
constexpr uint64_t kRetryMs = 1100;
static_assert(L::kNumberStep == static_cast<uint32_t>(coop::players::kMaxPeers), "a number step for each seat");

struct Line {
    bool                    open = false;
    uint64_t                key = 0;     // the occupant: the host's generation of the slot, a guest's connection
    uint32_t                serial = 0;  // so a stream's end finds the ledger it left from
    L::Ledger               ledger;
    coop::net::IntentBucket pictures;
    coop::net::IntentBucket words;
    uint64_t                retryAtMs = 0;
};

std::atomic<coop::net::Session*> g_session{nullptr};
std::atomic<const Taker*>        g_hostTaker{nullptr};
std::atomic<const Taker*>        g_guestTaker{nullptr};
Line     g_lines[coop::players::kMaxPeers];
uint32_t g_serial = 0;
bool     g_held = false;
bool     g_oversizeSaid = false;

bool IsHost(const coop::net::Session& s) { return s.role() == coop::net::Role::Host; }

uint64_t KeyOf(coop::net::Session& s, int slot) {
    return IsHost(s) ? s.peerGenerationForSlot(slot) : s.PeerConnectionOf(slot);
}

bool PrintOff() {
    static const bool off = coop::config::ResolveFlag(::coop::config_registry::rows::album_print_off);
    return off;
}

bool OrderOff() {
    static const bool off = coop::config::ResolveFlag(::coop::config_registry::rows::album_order_off);
    return off;
}

void Meta(uint32_t number, uint8_t (&meta)[B::kMetaBytes]) {
    std::memset(meta, 0, sizeof(meta));
    std::memcpy(meta, &number, sizeof(number));
}

// A guest's ledger of the host is there from the first thing owed to it, for as long as the connection.
Line* LineFor(int slot) {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || slot < 0 || slot >= coop::players::kMaxPeers) return nullptr;
    Line& l = g_lines[slot];
    if (!IsHost(*s) && slot == 0 && s->connected() && (!l.open || l.key != KeyOf(*s, 0))) Open(0);
    return l.open ? &l : nullptr;
}

// ---- the streams ----

void OnEnd(int slot, uint32_t serial, uint32_t number, const B::SendStatus& status) {
    Line& l = g_lines[slot];
    if (!l.open || l.serial != serial) return;
    L::StreamEnd end = L::StreamEnd::Done;
    if (status.state != B::SendState::Done) {
        const B::Reason why = status.reason;
        const bool judged = status.state == B::SendState::Refused &&
                            (why == B::Reason::SinkRefused || why == B::Reason::Bound || why == B::Reason::UnknownType ||
                             why == B::Reason::Direction || why == B::Reason::Malformed);
        end = judged ? L::StreamEnd::Refused : L::StreamEnd::Again;
    }
    if (end == L::StreamEnd::Again) l.retryAtMs = coop::net::NowMs() + kRetryMs;
    l.ledger.Ended(number, end);
}

void PumpPicture(int slot, Line& l, uint64_t now) {
    uint32_t number = 0;
    if (g_held || now < l.retryAtMs || !l.ledger.NextPicture(number)) return;
    if (!l.pictures.Take(L::kPictureSend, now)) return;
    std::vector<uint8_t> bytes;
    const int32_t index = static_cast<int32_t>(number);
    // Read when the stream starts, never queued: the album's entry, or the printed copy of a deleted one.
    if (!PA::Bytes(index, bytes) && !PA::PrintedBytes(index, bytes)) {
        l.ledger.Drop(number);
        l.pictures.Refund(L::kPictureSend);
        return;
    }
    if (bytes.size() > L::kPictureBytes) {
        if (!g_oversizeSaid) {
            g_oversizeSaid = true;
            UE_LOGW("photo_album: picture %u is %zu bytes, past the type's bound -- it is not sent", number, bytes.size());
        }
        l.ledger.Drop(number);
        l.pictures.Refund(L::kPictureSend);
        return;
    }
    uint8_t meta[B::kMetaBytes];
    Meta(number, meta);
    B::SendOptions opts;
    opts.onEnd = [slot, serial = l.serial, number](B::Handle, const B::SendStatus& st) { OnEnd(slot, serial, number, st); };
    l.ledger.Started(number);
    UE_LOGI("photo_album: sending picture %u (%zu bytes) to slot %d", number, bytes.size(), slot);
    B::Send(slot, B::kTypeAlbum, meta, std::make_shared<const B::Bytes>(std::move(bytes)), opts);
}

void PumpWords(coop::net::Session& s, int slot, Line& l, L::Word w, uint64_t now) {
    uint32_t ready[L::kWordsPerMessage];
    const int have = l.ledger.Words(w, ready, L::kWordsPerMessage, OrderOff());
    int count = 0;
    while (count < have && l.words.Take(L::kWordSend, now)) ++count;
    if (count == 0) return;
    const auto op = w == L::Word::Printed ? coop::net::AlbumOp::Printed : coop::net::AlbumOp::Deleted;
    if (!SendWords(s, slot, op, ready, count)) {
        for (int i = 0; i < count; ++i) l.words.Refund(L::kWordSend);
        return;
    }
    for (int i = 0; i < count; ++i) l.ledger.WordSent(ready[i], w);
}

// ---- the sink ----

struct Held {
    std::vector<uint8_t> jpeg;
    bool                 headerMatches = false;
};

// The side's taker: a stream from slot 0 is the host's, read by a guest.
const Taker* TakerFor(int slot) {
    return (slot == 0 ? g_guestTaker : g_hostTaker).load(std::memory_order_acquire);
}

bool NumberOf(const uint8_t (&meta)[B::kMetaBytes], uint32_t& number) {
    for (size_t i = sizeof(number); i < B::kMetaBytes; ++i)
        if (meta[i] != 0) return false;
    std::memcpy(&number, meta, sizeof(number));
    return true;
}

class AlbumSink final : public B::Sink {
public:
    B::Reason AdmitBegin(const B::StreamRef& ref) override {
        const Taker* const taker = TakerFor(ref.slot);
        uint32_t number = 0;
        if (!taker || !NumberOf(ref.meta, number)) return B::Reason::SinkRefused;
        return taker->admit(ref.slot, number, ref.totalBytes);
    }

    B::Result Validate(const B::StreamRef& ref, const B::Bytes& raw) override {
        B::Result result;
        const Taker* const taker = TakerFor(ref.slot);
        if (!taker) return result;
        auto held = std::make_shared<Held>();
        result.ok = taker->check(ref.slot, raw, held->headerMatches);
        if (result.ok) held->jpeg = raw;
        result.data = std::move(held);
        return result;
    }

    bool Apply(const B::StreamRef& ref, B::Result& result) override {
        const Taker* const taker = TakerFor(ref.slot);
        const auto held = std::static_pointer_cast<Held>(result.data);
        uint32_t number = 0;
        if (!taker || !held || !NumberOf(ref.meta, number)) return false;
        return taker->take(ref.slot, ref.connection, number, std::move(held->jpeg), held->headerMatches);
    }

    void Aborted(const B::StreamRef& ref, B::Reason why, B::Result*) override {
        const Taker* const taker = TakerFor(ref.slot);
        uint32_t number = 0;
        NumberOf(ref.meta, number);
        if (taker && (why == B::Reason::SinkRefused || why == B::Reason::Busy)) taker->refused(ref.slot, number);
    }
};

AlbumSink g_sink;

}  // namespace

void SetHostTaker(const Taker* taker) { g_hostTaker.store(taker, std::memory_order_release); }
void SetGuestTaker(const Taker* taker) { g_guestTaker.store(taker, std::memory_order_release); }

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    B::TypeSpec spec;
    spec.type = B::kTypeAlbum;
    spec.maxBytes = L::kPictureBytes;
    spec.maxRawBytes = L::kPictureBytes;
    spec.directions = B::kHostToClient | B::kClientToHost;
    spec.priority = 2;  // behind the world save and the pictures of the world's objects
    spec.sink = &g_sink;
    if (!B::RegisterType(spec)) UE_LOGE("photo_album: the Album type did not register -- no photograph can cross");
}

void Open(int slot) {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || slot < 0 || slot >= coop::players::kMaxPeers) return;
    Line& l = g_lines[slot];
    const uint64_t key = KeyOf(*s, slot);
    if (l.open && l.key == key) return;
    l = Line{};
    l.open = true;
    l.key = key;
    l.serial = ++g_serial;
}

void Close(int slot) {
    if (slot >= 0 && slot < coop::players::kMaxPeers) g_lines[slot] = Line{};
}

void CloseAll() {
    for (Line& l : g_lines) l = Line{};
}

bool AnyOpen() {
    for (const Line& l : g_lines)
        if (l.open) return true;
    return false;
}

void Owe(int slot, What what, uint32_t number) {
    Line* const l = LineFor(slot);
    if (!l) return;
    switch (what) {
    case What::Picture: l->ledger.OwePicture(number); break;
    case What::Printed:
        if (!PrintOff()) l->ledger.OwePrinted(number);
        break;
    case What::Deleted: l->ledger.OweDeleted(number); break;
    }
}

void OweAll(What what, uint32_t number, uint32_t exceptConnection) {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s) return;
    if (!IsHost(*s)) {
        Owe(0, what, number);
        return;
    }
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        if (!g_lines[slot].open) continue;
        if (exceptConnection != 0 && s->PeerConnectionOf(slot) == exceptConnection) continue;
        Owe(slot, what, number);
    }
}

void Drop(int slot, uint32_t number) {
    if (slot >= 0 && slot < coop::players::kMaxPeers && g_lines[slot].open) g_lines[slot].ledger.Drop(number);
}

bool Idle() {
    for (const Line& l : g_lines)
        if (l.open && !l.ledger.Empty()) return false;
    return true;
}

void Pump(coop::net::Session& session) {
    if (Idle() || !session.connected()) return;
    const uint64_t now = coop::net::NowMs();
    for (int slot = 0; slot < coop::players::kMaxPeers; ++slot) {
        Line& l = g_lines[slot];
        if (!l.open || l.ledger.Empty()) continue;
        if (l.key != KeyOf(session, slot)) {  // another occupant: what was owed left with the last one
            Close(slot);
            continue;
        }
        PumpWords(session, slot, l, L::Word::Printed, now);
        PumpWords(session, slot, l, L::Word::Deleted, now);
        PumpPicture(slot, l, now);
    }
}

bool SendWords(coop::net::Session& session, int slot, coop::net::AlbumOp op, const uint32_t* numbers, int count) {
    coop::net::AlbumPayload p{};
    if (count < 0 || count > L::kWordsPerMessage) return false;
    p.op = op;
    p.count = static_cast<uint8_t>(count);
    for (int i = 0; i < count; ++i) p.n[i] = numbers[i];
    const auto kind = IsHost(session) ? coop::net::ReliableKind::AlbumState : coop::net::ReliableKind::AlbumAsk;
    return session.SendReliableToSlot(slot, kind, &p, sizeof(p));
}

void SetHeld(bool held) { g_held = held; }

bool SendLoose(int slot, uint32_t number, std::vector<uint8_t>&& jpeg) {
    uint8_t meta[B::kMetaBytes];
    Meta(number, meta);
    return B::Send(slot, B::kTypeAlbum, meta, std::make_shared<const B::Bytes>(std::move(jpeg))).Valid();
}

}  // namespace coop::album_send

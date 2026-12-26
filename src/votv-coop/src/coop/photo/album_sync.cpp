// coop/photo/album_sync.cpp -- see coop/photo/album_sync.h.

#include "coop/photo/album_sync.h"

#include "coop/net/blob_chunks.h"
#include "coop/net/bulk/bulk_send.h"
#include "coop/net/bulk/bulk_types.h"
#include "coop/net/bulk/bulk_wire.h"
#include "coop/net/session.h"
#include "coop/object_content/formats/jpeg.h"
#include "coop/player/players_registry.h"
#include "coop/session/net_pump.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/photo_album.h"
#include "ue_wrap/devices/photography_plus.h"

#include <chrono>
#include <cstring>
#include <deque>
#include <memory>
#include <vector>

namespace coop::album_sync {
namespace {

namespace N  = coop::net;
namespace B  = coop::net::bulk;
namespace PA = ue_wrap::photo_album;
namespace sg = ue_wrap::script_gate;
using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

UE_FACT_FN(kRowPhoto, "album_sync", L"mainGamemode_C", L"photo", Declared);
UE_FACT_FN(kRowRemotePhoto, "mod.photography_plus", nullptr, L"Take Remote Photo", AnyClass);
constexpr int kTag = 0x414C4253;  // 'ALBS'

constexpr uint8_t kOpLayout = 1;
constexpr uint8_t kOpDeleted = 2;

// The camera's picture at its best quality is far beneath this; a client's stream past it is refused at its Begin.
constexpr uint32_t kMaxPicture = 2u << 20;
constexpr size_t   kMaxDeletes = 4096;        // numbers in one deletion message
constexpr int32_t  kMaxAhead = 4096;          // how far past the host's own album a client's number may lie
constexpr size_t   kMaxHeldFromClients = 48;  // pictures the host holds unapplied
constexpr milliseconds kScanEvery{250};
// The game appends a photograph some frames after its camera is asked for one, and Photography Plus reads the album's end to
// learn its number for some frames more. Nothing else goes into the album until both are over.
constexpr milliseconds kHoldAsked{2000};
constexpr milliseconds kHoldTaken{1500};
constexpr milliseconds kPageEvery{1000};

N::Session* g_session = nullptr;
bool        g_watched = false;
bool        g_registered = false;

int       g_step = 0;        // 0: nobody to share numbers with yet
uintptr_t g_world = 0;       // the album `g_seen` describes; 0 when none has been read
std::vector<PA::Entry> g_seen;
Clock::time_point g_nextScan{};
Clock::time_point g_holdUntil{};
bool              g_pageStale = false;
Clock::time_point g_nextPage{};

struct Arrived {
    int32_t                         index = 0;
    int                             slot = 0;
    std::shared_ptr<const B::Bytes> jpeg;
};
std::deque<Arrived> g_arrived;
// CLIENT: numbers the host said are deleted, waiting for the album like a picture does.
std::vector<int32_t> g_clearing;

struct JoinCut {
    bool                   taken = false;
    uintptr_t              world = 0;
    std::vector<PA::Entry> album;
};
JoinCut g_cuts[N::kMaxPeers];

coop::blob_chunks::Assembler g_assembler;
uint32_t g_seq = 1;
Counts   g_counts;
bool     g_noOwnNumbers = false;  // [dev] the drill's red
bool     g_holdArrivals = false;  // [dev]

bool IsHost() { return g_session && g_session->role() == N::Role::Host; }
bool Sharing() { return g_session && g_session->running() && g_session->connected(); }

int OwnSlot() { return IsHost() ? 0 : static_cast<int>(coop::players::Registry::Get().LocalPeerId()); }

// ---- the wire ----

void PutU32(std::vector<uint8_t>& b, uint32_t v) {
    for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i)));
}

void EncodeMeta(int32_t index, uint8_t out[B::kMetaBytes]) {
    std::memset(out, 0, B::kMetaBytes);
    std::memcpy(out, &index, sizeof(index));
}

// The number, or -1 when the meta is not one: every byte past it is zero.
int32_t DecodeMeta(const uint8_t* meta) {
    int32_t index;
    std::memcpy(&index, meta, sizeof(index));
    for (size_t i = sizeof(index); i < B::kMetaBytes; ++i)
        if (meta[i] != 0) return -1;
    return index;
}

void SendPicture(int slot, int32_t index, const B::BytesPtr& jpeg) {
    uint8_t meta[B::kMetaBytes];
    EncodeMeta(index, meta);
    B::SendOptions opts;
    opts.onEnd = [index, slot](B::Handle, const B::SendStatus& st) {
        if (st.state == B::SendState::Refused)
            UE_LOGW("album_sync: picture %d was not taken by slot %d: %s", index, slot, B::ReasonName(st.reason));
    };
    B::Send(slot, B::kTypeAlbum, meta, jpeg, opts);
    ++g_counts.sent;
}

// HOST: to every peer whose world stands, but `skip`.
void SendPictureToOthers(int skip, int32_t index, const B::BytesPtr& jpeg) {
    for (int s = 1; s < static_cast<int>(N::kMaxPeers); ++s)
        if (s != skip && g_session->IsSlotWorldReady(s)) SendPicture(s, index, jpeg);
}

std::vector<uint8_t> DeletionBlob(const std::vector<int32_t>& gone, size_t from, size_t count) {
    std::vector<uint8_t> b{kOpDeleted, static_cast<uint8_t>(count & 0xFF), static_cast<uint8_t>(count >> 8)};
    for (size_t i = 0; i < count; ++i) PutU32(b, static_cast<uint32_t>(gone[from + i]));
    return b;
}

void SendDeleted(const std::vector<int32_t>& gone, int toSlot) {
    for (size_t at = 0; at < gone.size(); at += kMaxDeletes) {
        const std::vector<uint8_t> b = DeletionBlob(gone, at, gone.size() - at < kMaxDeletes ? gone.size() - at : kMaxDeletes);
        if (!IsHost()) coop::blob_chunks::SendBlob(g_session, N::ReliableKind::AlbumAsk, g_seq++, b);
        else if (toSlot < 0) coop::blob_chunks::SendBlob(g_session, N::ReliableKind::AlbumState, g_seq++, b);
        else coop::blob_chunks::SendBlobToSlot(g_session, toSlot, N::ReliableKind::AlbumState, g_seq++, b);
    }
}

// The step covers every seated slot, in powers of two so that a guest more seldom moves it: a wider step only costs empty
// entries.
int StepForSeats() {
    int top = 0;
    for (int s = 1; s < static_cast<int>(N::kMaxPeers); ++s)
        if (g_session->IsSlotConnected(s)) top = s;
    int step = 2;
    while (step <= top) step *= 2;
    return step;
}

void SendLayout(int slot) {
    const std::vector<uint8_t> b{kOpLayout, static_cast<uint8_t>(g_step)};
    if (slot < 0) coop::blob_chunks::SendBlob(g_session, N::ReliableKind::AlbumState, g_seq++, b);
    else coop::blob_chunks::SendBlobToSlot(g_session, slot, N::ReliableKind::AlbumState, g_seq++, b);
}

// ---- the album ----

// Takes the album as it stands for what everybody has. False while there is none to read.
bool Prime() {
    const uintptr_t w = PA::World();
    if (!w || !PA::Ready() || !PA::Entries(g_seen)) return false;
    g_world = w;
    UE_LOGI("album_sync: the album is read, %zu entries", g_seen.size());
    return true;
}

bool Known() { return g_world != 0 && g_world == PA::World(); }

// After a write of ours: entry `index` as it stands is what was last seen, and any entry the write added.
void Resee(int32_t index) {
    std::vector<PA::Entry> now;
    if (!PA::Entries(now)) return;
    g_seen.resize(now.size());
    if (index >= 0 && index < static_cast<int32_t>(now.size())) g_seen[index] = now[index];
}

void AlbumGrewFromOutside() {
    const int32_t count = PA::Count();
    if (count > 0) ue_wrap::photography_plus::NoteAlbumEnd(count - 1);
    g_pageStale = true;
}

// A camera of this player's is about to append: the next number becomes one of this peer's own.
void PadToOwnNumber() {
    if (!Sharing() || g_step <= 0) return;
    g_holdUntil = Clock::now() + kHoldAsked;
    const int own = OwnSlot();
    if (own < 0 || own >= g_step || !Known() || !PA::Ready()) return;
    const int32_t count = PA::Count();
    const int32_t pad = ((own - count % g_step) + g_step) % g_step;
    if (count < 0 || pad == 0 || g_noOwnNumbers) return;
    if (!PA::PadTo(count + pad)) return;
    Resee(-1);
    ue_wrap::photography_plus::NoteAlbumEnd(count + pad - 1);
}

sg::Verdict OnPhotoPre(const sg::Call&) {
    PadToOwnNumber();
    return sg::Verdict::Run;
}

// What this player's game did to the album since the last look.
void Scan() {
    std::vector<PA::Entry> now;
    if (!PA::Entries(now)) return;
    std::vector<int32_t> gone;
    for (size_t i = 0; i < now.size(); ++i) {
        const PA::Entry was = i < g_seen.size() ? g_seen[i] : PA::Entry{};
        if (now[i] == was) continue;
        const int32_t index = static_cast<int32_t>(i);
        if (now[i].num == 0) {
            gone.push_back(index);
            continue;
        }
        auto jpeg = std::make_shared<B::Bytes>();
        if (!PA::Bytes(index, *jpeg) || jpeg->size() > kMaxPicture) {
            UE_LOGW("album_sync: picture %d (%d bytes) cannot be sent -- it stays on this laptop alone", index, now[i].num);
            continue;
        }
        g_holdUntil = Clock::now() + kHoldTaken;
        UE_LOGI("album_sync: picture %d taken here, %zu bytes", index, jpeg->size());
        if (IsHost()) SendPictureToOthers(0, index, jpeg);
        else SendPicture(0, index, jpeg);
    }
    g_seen = std::move(now);
    if (!gone.empty()) {
        UE_LOGI("album_sync: %zu picture(s) deleted here", gone.size());
        SendDeleted(gone, -1);
    }
}

// HOST: the asker's number is taken, or its picture cannot go in: it gets what the host has under that number.
void AnswerWithOwn(int slot, int32_t index) {
    auto own = std::make_shared<B::Bytes>();
    if (PA::Bytes(index, *own)) SendPicture(slot, index, own);
    else SendDeleted({index}, slot);
}

void PutArrived(const Arrived& a) {
    const int32_t count = PA::Count();
    if (IsHost()) {
        const bool free = a.index >= count || g_seen.size() <= static_cast<size_t>(a.index) || g_seen[a.index].num == 0;
        if (!free || a.index > count + kMaxAhead) {
            ++g_counts.refused;
            UE_LOGW("album_sync: HOST slot %d's picture %d refused (%s)", a.slot, a.index, free ? "a number far past the album" : "the number is taken");
            AnswerWithOwn(a.slot, a.index);
            return;
        }
    }
    if (!PA::Put(a.index, a.jpeg->data(), a.jpeg->size())) {
        ++g_counts.refused;
        UE_LOGW("album_sync: picture %d from slot %d could not be put in the album", a.index, a.slot);
        if (IsHost()) AnswerWithOwn(a.slot, a.index);
        return;
    }
    ++g_counts.put;
    Resee(a.index);
    AlbumGrewFromOutside();
    PA::RefreshPrints(a.index);
    UE_LOGI("album_sync: picture %d from slot %d is in the album (%zu bytes)", a.index, a.slot, a.jpeg->size());
    if (IsHost()) SendPictureToOthers(a.slot, a.index, a.jpeg);
}

void ClearListed(const std::vector<int32_t>& gone) {
    for (const int32_t index : gone) {
        if (index < 0 || index >= PA::Count() || !PA::Clear(index)) continue;
        Resee(index);
        ++g_counts.cleared;
        g_pageStale = true;
    }
}

// ---- the bulk type ----

class AlbumSink final : public B::Sink {
public:
    B::Reason AdmitBegin(const B::StreamRef& ref) override {
        if (DecodeMeta(ref.meta) < 0) return B::Reason::SinkRefused;
        return ref.rawBytes > kMaxPicture ? B::Reason::Bound : B::kAdmitted;
    }

    // Worker thread. The engine decodes nothing the walk has not passed, and nothing of another size than a camera's.
    B::Result Validate(const B::StreamRef&, const B::Bytes& raw) override {
        const coop::object_content::ObjectFacts facts{PA::kPhotoWidth, PA::kPhotoHeight, kMaxPicture};
        if (coop::object_content::formats::WalkJpeg(raw.data(), raw.size(), facts) != coop::object_content::FormatResult::Ok) return {};
        return B::Result{true, std::make_shared<B::Bytes>(raw), false};
    }

    bool Apply(const B::StreamRef& ref, B::Result& result) override {
        if (!Sharing() || !result.data) return false;
        if (IsHost() && g_arrived.size() >= kMaxHeldFromClients) return false;
        g_arrived.push_back(Arrived{DecodeMeta(ref.meta), ref.slot, std::static_pointer_cast<const B::Bytes>(result.data)});
        return true;
    }

    void Aborted(const B::StreamRef& ref, B::Reason why, B::Result*) override {
        UE_LOGI("album_sync: picture %d from slot %d did not arrive: %s", DecodeMeta(ref.meta), ref.slot, B::ReasonName(why));
    }
};
AlbumSink g_sink;

bool RegisterAlbumType() {
    B::TypeSpec s;
    s.type = B::kTypeAlbum;
    s.maxBytes = kMaxPicture;
    s.maxRawBytes = kMaxPicture;
    s.allowDeflate = false;  // a JPEG is compressed already
    s.directions = B::kHostToClient | B::kClientToHost;
    s.emptyAllowed = false;
    s.preWorld = false;
    s.priority = 2;
    s.sink = &g_sink;
    return B::RegisterType(s);
}

// The numbers of an op 2 blob; false when it is malformed.
bool ParseDeleted(const std::vector<uint8_t>& b, std::vector<int32_t>& out) {
    if (b.size() < 3 || b[0] != kOpDeleted) return false;
    const size_t n = b[1] | (static_cast<size_t>(b[2]) << 8);
    if (n > kMaxDeletes || b.size() != 3 + n * 4) return false;
    for (size_t i = 0; i < n; ++i) {
        int32_t v;
        std::memcpy(&v, b.data() + 3 + i * 4, sizeof(v));
        if (v < 0) return false;
        out.push_back(v);
    }
    return true;
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (!g_registered) {
        g_registered = RegisterAlbumType();
        if (!g_registered) UE_LOGE("album_sync: the Album type did not register -- photographs stay on the laptop they were taken for");
    }
    if (g_watched) return;
    g_watched = true;
    if (!sg::WatchName(kRowPhoto, kTag, &OnPhotoPre, nullptr) || !sg::WatchName(kRowRemotePhoto, kTag, &OnPhotoPre, nullptr))
        UE_LOGE("album_sync: a camera's watch was refused -- two photographs taken at once may take one number");
}

void Tick() {
    if (!Sharing()) return;
    const bool host = IsHost();
    if (!host && !coop::net_pump::HasAnnouncedWorldReady()) return;
    if (!Known() && !Prime()) return;
    const auto now = Clock::now();
    if (host) {
        const int step = StepForSeats();
        if (step > g_step) {   // never narrower in a session: a number given under a wider step stays its owner's
            g_step = step;
            SendLayout(-1);
        }
    }
    if (now >= g_nextScan) {
        g_nextScan = now + kScanEvery;
        Scan();
    }
    if (now >= g_holdUntil && !g_holdArrivals && PA::Ready()) {
        if (!g_clearing.empty()) {
            ClearListed(g_clearing);
            g_clearing.clear();
        }
        if (!g_arrived.empty()) {
            Scan();   // this player's own change is sent before another's lands over it
            const Arrived a = std::move(g_arrived.front());
            g_arrived.pop_front();
            PutArrived(a);
        }
    }
    if (g_pageStale && g_arrived.empty() && now >= g_nextPage) {
        g_nextPage = now + kPageEvery;
        g_pageStale = false;
        PA::RefreshPage();
    }
}

void CaptureJoinSnapshot(int slot) {
    if (slot < 1 || slot >= static_cast<int>(N::kMaxPeers)) return;
    JoinCut& c = g_cuts[slot];
    c.world = PA::World();
    c.taken = c.world != 0 && PA::Entries(c.album);
}

void CancelJoinSnapshot(int slot) {
    if (slot >= 0 && slot < static_cast<int>(N::kMaxPeers)) g_cuts[slot] = JoinCut{};
}

void QueueConnectBroadcastForSlot(int slot) {
    if (!IsHost() || slot < 1 || slot >= static_cast<int>(N::kMaxPeers)) return;
    const int step = StepForSeats();
    if (step > g_step) {
        g_step = step;
        SendLayout(-1);
    }
    SendLayout(slot);
    const JoinCut cut = std::move(g_cuts[slot]);
    g_cuts[slot] = JoinCut{};
    std::vector<PA::Entry> now;
    if (!cut.taken || !PA::Entries(now)) {
        UE_LOGW("album_sync: slot %d joined with no album noted at its save's cut -- pictures taken while it loaded are not sent", slot);
        return;
    }
    // A save slot loaded again holds every picture at a new address: only the lengths can be compared then.
    const bool sameWorld = cut.world == PA::World();
    std::vector<int32_t> gone;
    size_t owed = 0;
    for (size_t i = 0; i < now.size() || i < cut.album.size(); ++i) {
        const PA::Entry was = i < cut.album.size() ? cut.album[i] : PA::Entry{};
        const PA::Entry is = i < now.size() ? now[i] : PA::Entry{};
        if (sameWorld ? is == was : is.num == was.num) continue;
        if (is.num == 0) {
            gone.push_back(static_cast<int32_t>(i));
            continue;
        }
        auto jpeg = std::make_shared<B::Bytes>();
        if (!PA::Bytes(static_cast<int32_t>(i), *jpeg)) continue;
        SendPicture(slot, static_cast<int32_t>(i), jpeg);
        ++owed;
    }
    if (!gone.empty()) SendDeleted(gone, slot);
    UE_LOGI("album_sync: slot %d is owed %zu picture(s) and %zu deletion(s)", slot, owed, gone.size());
}

void OnState(const N::BlobChunkPayload& p, int senderSlot) {
    std::vector<uint8_t> b;
    if (IsHost() || !g_assembler.OnChunk(p, static_cast<uint8_t>(senderSlot), b) || b.empty()) return;
    if (b[0] == kOpLayout && b.size() == 2 && b[1] >= 1 && b[1] <= N::kMaxPeers) {
        g_step = b[1];
        return;
    }
    if (!ParseDeleted(b, g_clearing)) UE_LOGW("album_sync: a malformed album message (%zu bytes) -- dropped", b.size());
}

void OnAsk(const N::BlobChunkPayload& p, int senderSlot) {
    std::vector<uint8_t> b;
    if (!IsHost() || senderSlot <= 0 || !g_assembler.OnChunk(p, static_cast<uint8_t>(senderSlot), b)) return;
    std::vector<int32_t> gone;
    if (!ParseDeleted(b, gone)) {
        UE_LOGW("album_sync: HOST a malformed deletion from slot %d (%zu bytes) -- dropped", senderSlot, b.size());
        return;
    }
    if (!Known()) return;
    ClearListed(gone);
    SendDeleted(gone, -1);
    UE_LOGI("album_sync: HOST slot %d deleted %zu picture(s)", senderSlot, gone.size());
}

void OnDisconnectSlot(int slot) {
    if (slot < 0 || slot >= static_cast<int>(N::kMaxPeers)) return;
    g_assembler.ClearSlot(static_cast<uint8_t>(slot));
    CancelJoinSnapshot(slot);
}

void OnDisconnect() {
    if (g_counts.sent || g_counts.put || g_counts.cleared || g_counts.refused)
        UE_LOGI("album_sync: session end -- sent %u, put %u, cleared %u, refused %u", g_counts.sent, g_counts.put, g_counts.cleared,
                g_counts.refused);
    g_counts = Counts{};
    g_step = 0;
    g_world = 0;
    g_seen.clear();
    g_arrived.clear();
    g_clearing.clear();
    g_assembler.Clear();
    for (JoinCut& c : g_cuts) c = JoinCut{};
    g_holdUntil = {};
    g_pageStale = false;
}

Counts Read() {
    Counts c = g_counts;
    c.step = g_step;
    return c;
}

int32_t AddOwn(const std::vector<uint8_t>& jpeg) {
    if (!Known() || !PA::Ready()) return -1;
    PadToOwnNumber();
    const int32_t index = PA::Count();
    if (!PA::Put(index, jpeg.data(), jpeg.size())) return -1;
    g_pageStale = true;
    return index;
}

void DevCameraIsAsked() { PadToOwnNumber(); }
void DevSetNoOwnNumbers(bool on) { g_noOwnNumbers = on; }
void DevHoldArrivals(bool on) { g_holdArrivals = on; }

}  // namespace coop::album_sync

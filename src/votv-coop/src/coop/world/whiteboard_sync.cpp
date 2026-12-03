// coop/world/whiteboard_sync.cpp -- see coop/world/whiteboard_sync.h.

#include "coop/world/whiteboard_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/whiteboard.h"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <string>
#include <vector>

namespace coop::whiteboard_sync {
namespace {

namespace N  = coop::net;
namespace W  = ue_wrap::whiteboard;
namespace BC = coop::blob_chunks;
namespace sg = ue_wrap::script_gate;
namespace E  = ue_wrap::engine;

// 0.9.0n. A player changes a board's picture one way: a stroke. whiteboard_C::initDraw(true, pen) starts one, the
// surface's tick draws while the button is held (a wiper's `erase` pen rubs out the same way), and the board's Release,
// the button's release, ends it with initDraw(false). There is no clear: the board's sprint-use runs TextureToString
// while the surface's `texstring` is empty, and nothing fills it, so its stringToTexture("") branch never runs. The only
// other writes are the board's begin play (makeRT, blank) and its loadData (stringToTexture, the save's picture), which
// every peer runs for itself.
UE_FACT_FN(kRowInitDraw, "whiteboard_sync", L"whiteboard_C", L"initDraw", Declared);
constexpr int      kTagInitDraw = 0x57425032;   // 'WBP2'
constexpr size_t   kMaxBoards = 16;
constexpr size_t   kBlobHead = 16;            // [u64 key][u32 revision][u32 picture length]
constexpr uint64_t kSendGapMs = 200;          // one board's pictures, at most five a second
constexpr uint64_t kRescanMs = 30000;         // a full object-array walk: rare, and the list survives it
constexpr uint64_t kForcedRescanMs = 1000;    // a picture naming an unknown board rescans, at most once a second
constexpr uint64_t kAskGapMs = 100;           // HOST: one sender's pictures, at most ten a second (a client sends five)
constexpr float    kReachCm = 800.f;          // HOST: a sender's body within this of the board it drew on
constexpr auto     kAssemblyTtl = std::chrono::seconds(20);

struct Board {
    void*       prop = nullptr;
    void*       surface = nullptr;
    uint64_t    key = 0;
    uint64_t    sentAt = 0;
    bool        dirtyLocal = false; // this peer's own finished stroke is not sent yet
    // The board's revision. HOST: its own, one more for each change it takes. CLIENT: the host's revision its board
    // shows, which its next stroke is drawn on; a sent stroke counts one on, as the host counts it when it takes it.
    uint32_t    rev = 0;
    uint32_t    pendingRev = 0;
    bool        said = false;       // the unreadable-board warning was given once
    bool        hasPending = false; // a picture from the wire, held while this peer draws on the board
    uint32_t    pendingLen = 0;
    std::string pending;
};

std::atomic<N::Session*> g_session{nullptr};
std::vector<Board> g_boards;
uint64_t g_rescanAt = 0;
uint64_t g_forcedAt = 0;
uint64_t g_sweepAt = 0;
uint32_t g_blobSeq = 1;
uint64_t g_lastAsk[N::kMaxPeers] = {};
uint64_t g_counts[static_cast<size_t>(Count::kCount)] = {};
BC::Assembler g_asm;
bool g_watched = false, g_settled = false;

uint64_t NowMs() { return ::GetTickCount64(); }
bool IsHost() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == N::Role::Host;
}
bool IsClient() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == N::Role::Client;
}
void Note(Count c) { ++g_counts[static_cast<size_t>(c)]; }
unsigned long long Hex(uint64_t k) { return static_cast<unsigned long long>(k); }

Board* FindByProp(void* prop) {
    for (Board& b : g_boards)
        if (b.prop == prop) return &b;
    return nullptr;
}
Board* FindBySurface(void* surface) {
    for (Board& b : g_boards)
        if (b.surface == surface) return &b;
    return nullptr;
}
Board* FindByKey(uint64_t key) {
    for (Board& b : g_boards)
        if (b.key == key) return &b;
    return nullptr;
}

// The board list. `force` rescans now (at most once a second), for a picture naming a board this peer has not listed.
void Rescan(uint64_t now, bool force = false) {
    if (force) {
        if (now < g_forcedAt) return;
        g_forcedAt = now + kForcedRescanMs;
    } else if (now < g_rescanAt) {   // the timer holds while the list is empty too: the walk is the cost
        return;
    }
    g_rescanAt = now + kRescanMs;
    std::vector<void*> props;
    W::FindBoards(props, kMaxBoards);
    std::vector<Board> kept;
    for (void* prop : props) {
        void* const surface = W::SurfaceOf(prop);
        const uint64_t key = W::KeyOf(prop);
        if (!surface || !key) continue;   // a board whose prop has no sync key yet is listed on a later scan
        Board b;
        if (const Board* const old = FindByProp(prop)) b = *old;
        b.prop = prop;
        b.surface = surface;
        b.key = key;
        kept.push_back(std::move(b));
    }
    g_boards.swap(kept);
    static size_t said = static_cast<size_t>(-1);
    if (g_boards.size() != said) {
        said = g_boards.size();
        UE_LOGI("whiteboard_sync: %zu board(s) in the world", said);
    }
}

// The picture of one board as the wire carries it: [u64 key][u32 revision][u32 length][bytes].
bool Encode(Board& b, uint32_t rev, std::vector<uint8_t>& blob) {
    const std::string picture = W::PictureOf(b.surface);
    if (picture.empty()) return false;
    blob.assign(kBlobHead + picture.size(), 0);
    std::memcpy(blob.data(), &b.key, 8);
    std::memcpy(blob.data() + 8, &rev, 4);
    const uint32_t len = static_cast<uint32_t>(picture.size());
    std::memcpy(blob.data() + 12, &len, 4);
    std::memcpy(blob.data() + kBlobHead, picture.data(), picture.size());
    return true;
}

// HOST: this board's picture and revision to one slot (a joiner, or a sender whose picture was refused).
bool SendBoardTo(Board& b, int slot) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    std::vector<uint8_t> blob;
    if (!s || !W::CanRead(b.surface) || !Encode(b, b.rev, blob)) return false;
    if (!BC::FitsWire(blob)) {
        UE_LOGW("whiteboard_sync: board %016llx's picture is %zu bytes and does not fit the wire -- not sent", Hex(b.key),
                blob.size() - kBlobHead);
        Note(Count::Refused);
        return false;
    }
    if (!BC::SendBlobToSlot(s, slot, N::ReliableKind::BoardImage, g_blobSeq++, blob)) return false;
    Note(Count::Sent);
    return true;
}

// A stroke this peer finished on its own board (`dirtyLocal`): a client tells the host, and the host tells the world. Within
// the gap after the last send the change stays marked, and the tick sends it once the gap has passed.
void OnBoardChanged(Board& b, const char* how) {
    if (b.sentAt && NowMs() < b.sentAt + kSendGapMs) return;
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !(IsHost() || IsClient())) return;
    if (!W::CanRead(b.surface)) {
        if (!b.said) {
            b.said = true;
            UE_LOGW("whiteboard_sync: board %016llx has no render target to read -- not synced", Hex(b.key));
        }
        return;
    }
    // The host's change is its next revision; a client's is drawn on the revision its board shows.
    const bool client = IsClient();
    const uint32_t rev = client ? b.rev : b.rev + 1;
    std::vector<uint8_t> blob;
    if (!Encode(b, rev, blob)) {
        if (!b.said) {
            b.said = true;
            UE_LOGW("whiteboard_sync: board %016llx's picture did not read", Hex(b.key));
        }
        return;
    }
    const size_t bytes = blob.size() - kBlobHead;
    if (!BC::FitsWire(blob)) {
        UE_LOGW("whiteboard_sync: board %016llx's picture is %zu bytes and does not fit the wire -- not sent", Hex(b.key),
                bytes);
        Note(Count::Refused);
        return;
    }
    // A client's default route is the host; the host's is every client.
    const bool ok = BC::SendBlob(s, N::ReliableKind::BoardImage, g_blobSeq++, blob);
    if (!ok) {
        UE_LOGW("whiteboard_sync: board %016llx's picture (%zu bytes) did not send", Hex(b.key), bytes);
        return;
    }
    b.sentAt = NowMs();
    b.dirtyLocal = false;
    b.rev = rev + (client ? 1u : 0u);   // a client counts its stroke on as the host will; a refusal sets it back
    // A picture the wire brought while this peer drew is dropped: the host's answer to this stroke (taken, or refused
    // with the host's picture) is what this board shows next.
    b.hasPending = false;
    b.pending.clear();
    Note(Count::Sent);
    UE_LOGI("whiteboard_sync: board %016llx changed (%s, %zu bytes) -- sent %s, revision %u", Hex(b.key), how, bytes,
            client ? "to the host" : "to every peer", b.rev);
}

// The wire's picture onto this peer's board.
bool Apply(Board& b, const std::string& picture, uint32_t len, uint32_t rev, int senderSlot) {
    if (!W::ApplyPicture(b.surface, picture)) {
        Note(Count::Refused);
        UE_LOGW("whiteboard_sync: slot %d's picture did not apply here", senderSlot);
        return false;
    }
    b.dirtyLocal = false;
    b.rev = rev;
    Note(Count::Applied);
    UE_LOGI("whiteboard_sync: board %016llx took slot %d's picture (%u bytes, revision %u)", Hex(b.key), senderSlot,
            len, rev);
    return true;
}

// HOST: whether slot `slot` may have drawn on `b` now: its body within reach of the board, not flooding, and its stroke
// drawn on the board as the host has it (`rev`, the revision the sender's board showed). A stroke drawn on an older
// picture would undo every change taken since.
bool Judge(const Board& b, int slot, uint32_t rev) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    void* const body = rp && rp->valid() ? rp->GetActor() : nullptr;
    ue_wrap::FVector at{}, by{};
    const bool reach = body && ue_wrap::reflection::IsLive(body) && E::TryGetActorLocation(b.prop, at) &&
                       E::TryGetActorLocation(body, by) &&
                       (at.X - by.X) * (at.X - by.X) + (at.Y - by.Y) * (at.Y - by.Y) + (at.Z - by.Z) * (at.Z - by.Z) <=
                           kReachCm * kReachCm;
    const uint64_t now = NowMs();
    const bool soon = g_lastAsk[slot] && now < g_lastAsk[slot] + kAskGapMs;
    const bool current = rev == b.rev;
    // The host drawing on the board, or holding a finished stroke of its own back: its stroke goes out on the board as
    // it stands, so a client's change taken now would be undone by it.
    const bool busy = W::IsActive(b.surface) || b.dirtyLocal;
    if (reach && !soon && current && !busy) {
        g_lastAsk[slot] = now;
        return true;
    }
    if (!current) Note(Count::Stale);
    static uint32_t s_said = 0;
    if (++s_said <= 8)
        UE_LOGW("whiteboard_sync: slot %d's picture for board %016llx refused (%s)", slot, Hex(b.key),
                !reach ? "not within reach of it" : soon ? "too soon" : !current ? "drawn on an older picture"
                                                                          : "the host is drawing on it");
    if (!current && s_said <= 8)
        UE_LOGI("whiteboard_sync: slot %d drew on revision %u, the board is at %u", slot, rev, b.rev);
    return false;
}

// HOST: a peer's picture landed here; every other peer gets the same bytes, never a re-encode of this peer's board (a
// re-read lags the strokes that arrived meanwhile, and applying it erases them).
void RelayToAll(const std::vector<uint8_t>& blob, int senderSlot) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s) return;
    for (int slot = 1; slot < static_cast<int>(N::kMaxPeers); ++slot) {
        if (slot == senderSlot || !s->IsSlotWorldReady(slot)) continue;
        if (BC::SendBlobToSlot(s, slot, N::ReliableKind::BoardImage, g_blobSeq++, blob)) Note(Count::Sent);
    }
}

// This peer changed the board whose surface is `surface`.
void MarkChanged(void* surface, const char* how) {
    if (!surface || !(IsHost() || IsClient())) return;
    Board* b = FindBySurface(surface);
    if (!b) {   // a board placed after this peer's last scan
        Rescan(NowMs(), true);
        b = FindBySurface(surface);
    }
    if (!b) return;
    b->dirtyLocal = true;
    OnBoardChanged(*b, how);
}

// initDraw(false): a stroke ended (a wiper's too).
void OnInitDrawPost(const sg::Call& c) {
    if (c.tag != kTagInitDraw || !c.locals || !c.function) return;
    int32_t off = -1;
    uint8_t mask = 0;
    if (!ue_wrap::reflection::FindBoolProperty(c.function, L"active", off, mask) || off < 0) return;
    if ((c.locals[off] & mask) == 0) MarkChanged(c.object, "stroke ended");
}

}  // namespace

// subsystems::Install is a retry pump, re-entered every net_pump tick: this only keeps the session. The board list and
// the half-received pictures live until the session ends (OnDisconnect).
void Install(coop::net::Session* session) { g_session.store(session, std::memory_order_release); }

void Tick() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return;
    if (!g_watched) {   // once a process: the watch outlives the session, and its handler checks the role
        g_watched = true;
        if (!sg::WatchName(kRowInitDraw, kTagInitDraw, nullptr, &OnInitDrawPost))
            UE_LOGE("whiteboard_sync: the watch on a board's stroke end was refused -- its strokes do not cross");
    }
    if (!g_settled) {
        sg::ResolvePendingNames();
        if (sg::NameWatchSettled(kRowInitDraw, kTagInitDraw)) {
            g_settled = true;
            if (sg::NameWatchLive(kRowInitDraw, kTagInitDraw)) UE_LOGI("whiteboard_sync: the watch on a board's stroke end is live");
            else UE_LOGE("whiteboard_sync: the stroke-end watch is not live -- a board's strokes stay on its drawer's board");
        }
    }
    const uint64_t now = NowMs();
    if (now >= g_sweepAt) {
        g_sweepAt = now + 1000;
        if (!g_asm.Idle()) g_asm.Sweep(std::chrono::steady_clock::now(), kAssemblyTtl);
    }
    Rescan(now);
    if (g_boards.empty()) return;
    for (Board& b : g_boards) {
        if (W::IsActive(b.surface)) continue;   // a stroke runs here: nothing is sent or applied until it ends
        // A change of this peer's own that the send gap held back goes out now. It is newer than a picture the wire
        // brought meanwhile: its send drops that one.
        if (b.dirtyLocal) {
            OnBoardChanged(b, "held change");
            continue;
        }
        // A picture the wire brought while this peer drew, applied now that the stroke has ended.
        if (b.hasPending) {
            const std::string picture = std::move(b.pending);
            b.pending.clear();
            b.hasPending = false;
            Apply(b, picture, b.pendingLen, b.pendingRev, 0);
        }
    }
}

void OnChunk(const N::BlobChunkPayload& chunk, int senderSlot) {
    // A client takes the host's pictures alone; the host takes each client's.
    if (IsClient() ? senderSlot != 0 : (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)))
        return;
    std::vector<uint8_t> blob;
    if (!g_asm.OnChunk(chunk, static_cast<uint8_t>(senderSlot), blob)) return;   // inflates a deflated picture
    if (blob.size() <= kBlobHead) return;
    uint64_t key = 0;
    uint32_t rev = 0, len = 0;
    std::memcpy(&key, blob.data(), 8);
    std::memcpy(&rev, blob.data() + 8, 4);
    std::memcpy(&len, blob.data() + 12, 4);
    if (len == 0 || len != blob.size() - kBlobHead) {
        UE_LOGW("whiteboard_sync: slot %d's picture header says %u bytes over %zu -- dropped", senderSlot, len,
                blob.size() - kBlobHead);
        return;
    }
    Board* b = FindByKey(key);
    if (!b) {   // a board placed after this peer's last scan
        Rescan(NowMs(), true);
        b = FindByKey(key);
    }
    if (!b) {
        UE_LOGW("whiteboard_sync: slot %d's picture names board %016llx, which this world does not hold -- dropped",
                senderSlot, Hex(key));
        return;
    }
    if (IsHost()) {
        if (!Judge(*b, senderSlot, rev)) {
            SendBoardTo(*b, senderSlot);   // the sender's board back to the host's picture and revision
            return;
        }
        rev = b->rev + 1;   // the change taken: the board's next revision, which the others are told
        std::memcpy(blob.data() + 8, &rev, 4);
        RelayToAll(blob, senderSlot);
    }
    std::string picture(reinterpret_cast<const char*>(blob.data() + kBlobHead), len);
    // A picture applied while this peer draws would erase the stroke under its pen: it waits for the stroke to end.
    if (W::IsActive(b->surface) || b->dirtyLocal) {
        b->pending = std::move(picture);
        b->pendingLen = len;
        b->pendingRev = rev;
        b->hasPending = true;
        return;
    }
    Apply(*b, picture, len, rev, senderSlot);
}

void OnPeerWorldReady(int slot) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != N::Role::Host || slot <= 0) return;
    Rescan(NowMs(), true);
    size_t sent = 0;
    for (Board& b : g_boards)
        if (SendBoardTo(b, slot)) {
            ++sent;
            Note(Count::JoinSent);
        }
    UE_LOGI("whiteboard_sync: slot %d's world is up -- %zu of %zu board picture(s) sent", slot, sent, g_boards.size());
}

void OnPeerLeftSlot(int slot) {
    if (slot <= 0 || slot >= static_cast<int>(N::kMaxPeers)) return;
    g_asm.ClearSlot(static_cast<uint8_t>(slot));
    g_lastAsk[slot] = 0;
}

// The drill's red arm: the join answer is skipped, so the drill must go red.
bool RedArm() { return coop::config::ResolveFlag(::coop::config_registry::rows::board_drill_off); }

void ForceJoinAnswer(int slot) {
    if (RedArm()) {
        UE_LOGI("whiteboard_sync: board drill red arm -- the join answer is skipped");
        return;
    }
    OnPeerWorldReady(slot);
}

uint64_t SentCount() { return g_counts[static_cast<size_t>(Count::Sent)]; }
uint64_t AppliedCount() { return g_counts[static_cast<size_t>(Count::Applied)]; }

bool SlotReady(int slot) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && slot > 0 && s->IsSlotWorldReady(slot);
}

void OnDisconnect() {
    g_boards.clear();
    g_rescanAt = 0;   // the next session lists its boards at its first tick, not when this one's timer runs out
    g_forcedAt = 0;
    g_asm.Clear();
    for (uint64_t& t : g_lastAsk) t = 0;
    if (g_counts[static_cast<size_t>(Count::Sent)] || g_counts[static_cast<size_t>(Count::Applied)])
        UE_LOGI("whiteboard_sync: session end -- sent %llu, applied %llu, refused %llu, join sent %llu",
                static_cast<unsigned long long>(g_counts[static_cast<size_t>(Count::Sent)]),
                static_cast<unsigned long long>(g_counts[static_cast<size_t>(Count::Applied)]),
                static_cast<unsigned long long>(g_counts[static_cast<size_t>(Count::Refused)]),
                static_cast<unsigned long long>(g_counts[static_cast<size_t>(Count::JoinSent)]));
    for (uint64_t& v : g_counts) v = 0;
    g_blobSeq = 1;
}

}  // namespace coop::whiteboard_sync

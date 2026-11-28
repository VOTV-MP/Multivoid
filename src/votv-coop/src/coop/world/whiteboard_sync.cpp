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
#include <map>
#include <string>
#include <vector>

namespace coop::whiteboard_sync {
namespace {

namespace N  = coop::net;
namespace W  = ue_wrap::whiteboard;
namespace BC = coop::blob_chunks;
namespace sg = ue_wrap::script_gate;
namespace E  = ue_wrap::engine;

UE_FACT_FN(kRowRelease, "whiteboard_sync", L"prop_whiteboard_C", L"Release", Declared);
constexpr int      kTagRelease = 0x57425031;  // 'WBP1'
constexpr size_t   kMaxBoards = 16;
constexpr size_t   kBlobHead = 12;            // [u64 key][u32 picture length]
constexpr uint64_t kSendGapMs = 200;          // one board's pictures, at most five a second
constexpr uint64_t kRescanMs = 30000;         // a full object-array walk: rare, and the list survives it
constexpr uint64_t kForcedRescanMs = 1000;    // a picture naming an unknown board rescans, at most once a second
constexpr uint64_t kSafetyMs = 1000;          // idle: one read a second, which is the visible latency of a stroke
constexpr uint64_t kActiveMs = 400;           // a stroke runs: two and a half reads a second
constexpr uint64_t kEchoGraceMs = 2000;       // after the wire wrote a board, its own re-encode is not a change
constexpr uint64_t kAskGapMs = 100;           // HOST: one sender's pictures, at most ten a second (a client sends five)
constexpr float    kReachCm = 800.f;          // HOST: a sender's body within this of the board it drew on
constexpr auto     kAssemblyTtl = std::chrono::seconds(20);

struct Board {
    void*       prop = nullptr;
    void*       surface = nullptr;
    uint64_t    key = 0;
    uint64_t    sentAt = 0;
    uint64_t    appliedAt = 0;      // when the wire last put a picture here, so a poll does not echo it back
    bool        dirtyLocal = false; // this peer's own finished stroke is not sent yet
    bool        said = false;       // the unreadable-board warning was given once
    bool        hasPending = false; // a picture from the wire, held while this peer draws on the board
    uint32_t    pendingLen = 0;
    std::string pending;
};

std::atomic<N::Session*> g_session{nullptr};
std::vector<Board> g_boards;
uint64_t g_rescanAt = 0;
uint64_t g_forcedAt = 0;
uint64_t g_safetyAt = 0;
uint64_t g_sweepAt = 0;
uint32_t g_blobSeq = 1;
uint64_t g_lastAsk[N::kMaxPeers] = {};
uint64_t g_counts[static_cast<size_t>(Count::kCount)] = {};
BC::Assembler g_asm;
// The last picture length per board key: kept outside the board list, which a rescan rebuilds, so a scan can never make
// a board look changed and start an echo.
std::map<uint64_t, size_t> g_lastSize;
bool g_watchLive = false;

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
    } else if (now < g_rescanAt && !g_boards.empty()) {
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

// The picture of one board as the wire carries it: [u64 key][u32 length][bytes].
bool Encode(Board& b, std::vector<uint8_t>& blob) {
    const std::string picture = W::PictureOf(b.surface);
    if (picture.empty()) return false;
    blob.assign(kBlobHead + picture.size(), 0);
    std::memcpy(blob.data(), &b.key, 8);
    const uint32_t len = static_cast<uint32_t>(picture.size());
    std::memcpy(blob.data() + 8, &len, 4);
    std::memcpy(blob.data() + kBlobHead, picture.data(), picture.size());
    g_lastSize[b.key] = picture.size();
    return true;
}

// HOST: this board's picture to one slot (a joiner, or a sender whose picture was refused).
bool SendBoardTo(Board& b, int slot) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    std::vector<uint8_t> blob;
    if (!s || !W::CanRead(b.surface) || !Encode(b, blob)) return false;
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

// A picture this peer's own board gained: a client tells the host, and the host tells the world.
void OnBoardChanged(Board& b, const char* how) {
    if (b.sentAt && NowMs() < b.sentAt + kSendGapMs) return;   // coalesce a burst of strokes; the poll sends the last
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !(IsHost() || IsClient())) return;
    if (!W::CanRead(b.surface)) {
        if (!b.said) {
            b.said = true;
            UE_LOGW("whiteboard_sync: board %016llx has no render target to read -- not synced", Hex(b.key));
        }
        return;
    }
    std::vector<uint8_t> blob;
    if (!Encode(b, blob)) {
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
    const bool client = IsClient();
    // A client's default route is the host; the host's is every client.
    const bool ok = BC::SendBlob(s, N::ReliableKind::BoardImage, g_blobSeq++, blob);
    if (!ok) {
        UE_LOGW("whiteboard_sync: board %016llx's picture (%zu bytes) did not send", Hex(b.key), bytes);
        return;
    }
    b.sentAt = NowMs();
    b.dirtyLocal = false;
    // This peer's picture is newer than any picture the wire brought while it drew: that one is dropped, not applied
    // over the strokes just sent.
    b.hasPending = false;
    b.pending.clear();
    Note(Count::Sent);
    UE_LOGI("whiteboard_sync: board %016llx changed (%s, %zu bytes) -- sent %s", Hex(b.key), how, bytes,
            client ? "to the host" : "to every peer");
}

// The wire's picture onto this peer's board.
bool Apply(Board& b, const std::string& picture, uint32_t len, int senderSlot) {
    if (!W::ApplyPicture(b.surface, picture)) {
        Note(Count::Refused);
        UE_LOGW("whiteboard_sync: slot %d's picture did not apply here", senderSlot);
        return false;
    }
    b.dirtyLocal = false;
    g_lastSize[b.key] = len;   // the length that came over the wire, whatever this peer's re-encode says
    b.appliedAt = NowMs();
    Note(Count::Applied);
    UE_LOGI("whiteboard_sync: board %016llx took slot %d's picture (%u bytes)", Hex(b.key), senderSlot, len);
    return true;
}

// HOST: whether slot `slot` may have drawn on `b` now: its body within reach of the board, and not flooding.
bool Judge(const Board& b, int slot) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    void* const body = rp && rp->valid() ? rp->GetActor() : nullptr;
    ue_wrap::FVector at{}, by{};
    const bool reach = body && ue_wrap::reflection::IsLive(body) && E::TryGetActorLocation(b.prop, at) &&
                       E::TryGetActorLocation(body, by) &&
                       (at.X - by.X) * (at.X - by.X) + (at.Y - by.Y) * (at.Y - by.Y) + (at.Z - by.Z) * (at.Z - by.Z) <=
                           kReachCm * kReachCm;
    const uint64_t now = NowMs();
    const bool soon = g_lastAsk[slot] && now < g_lastAsk[slot] + kAskGapMs;
    if (reach && !soon) {
        g_lastAsk[slot] = now;
        return true;
    }
    static uint32_t s_said = 0;
    if (++s_said <= 4)
        UE_LOGW("whiteboard_sync: slot %d's picture for board %016llx refused (%s)", slot, Hex(b.key),
                reach ? "too soon" : "not within reach of it");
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

// A stroke ended on `prop`: this peer's board changed.
void OnReleasePost(const sg::Call& c) {
    if (!c.object) return;
    Board* const b = FindByProp(c.object);
    if (!b) return;
    b->dirtyLocal = true;
    OnBoardChanged(*b, "stroke released");
}

}  // namespace

// subsystems::Install is a retry pump, re-entered every net_pump tick: this only keeps the session. The board list and
// the half-received pictures live until the session ends (OnDisconnect).
void Install(coop::net::Session* session) { g_session.store(session, std::memory_order_release); }

void Tick() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return;
    if (!g_watchLive) {
        g_watchLive = sg::WatchName(kRowRelease, kTagRelease, nullptr, &OnReleasePost);
        if (g_watchLive) UE_LOGI("whiteboard_sync: the watch on prop_whiteboard_C.Release is live");
    }
    const uint64_t now = NowMs();
    if (now >= g_sweepAt) {
        g_sweepAt = now + 1000;
        if (!g_asm.Idle()) g_asm.Sweep(std::chrono::steady_clock::now(), kAssemblyTtl);
    }
    Rescan(now);
    if (g_boards.empty()) return;
    // A picture the wire brought while this peer drew waits for the stroke to end. A finished stroke of this peer's own
    // that is not sent yet is newer: it goes out first, and its send drops the held picture.
    for (Board& b : g_boards) {
        if (!b.hasPending || W::IsActive(b.surface)) continue;
        if (b.dirtyLocal) {
            OnBoardChanged(b, "stroke released");
            continue;
        }
        const std::string picture = std::move(b.pending);
        b.pending.clear();
        b.hasPending = false;
        Apply(b, picture, b.pendingLen, 0);
    }
    // The detector: a board's picture is read once a second on EVERY peer (more often while a stroke runs), and a picture
    // whose length moved is sent. A stroke can end without announcing anything (a full clear), so the poll is the lane's
    // floor; the Release watch above only makes a stroke's last picture go out sooner.
    if (now < g_safetyAt) return;
    bool active = false;
    for (const Board& b : g_boards)
        if (W::IsActive(b.surface)) active = true;
    g_safetyAt = now + (active ? kActiveMs : kSafetyMs);
    for (Board& b : g_boards) {
        // The picture's LENGTH is the change signal: an identical board re-encodes to a different string but the same
        // length, while a stroke, an eraser pass or a clear move it. Applying a picture from the wire refreshes this, so
        // a board the wire wrote is never sent back.
        if (!W::CanRead(b.surface) || b.hasPending) continue;
        const std::string picture = W::PictureOf(b.surface);
        if (picture.empty()) {
            if (!b.said) {
                b.said = true;
                UE_LOGW("whiteboard_sync: board %016llx's picture did not read -- not synced", Hex(b.key));
            }
            continue;
        }
        if (now < b.appliedAt + kEchoGraceMs) {   // the wire just wrote this board: absorb this peer's own re-encode
            g_lastSize[b.key] = picture.size();
            continue;
        }
        const auto last = g_lastSize.find(b.key);
        if (last != g_lastSize.end() && picture.size() == last->second) continue;
        if (last == g_lastSize.end()) {   // first read of this board: its picture as it stands is no change
            g_lastSize[b.key] = picture.size();
            continue;
        }
        OnBoardChanged(b, "poll");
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
    uint32_t len = 0;
    std::memcpy(&key, blob.data(), 8);
    std::memcpy(&len, blob.data() + 8, 4);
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
        if (!Judge(*b, senderSlot)) {
            SendBoardTo(*b, senderSlot);   // the sender's board back to the host's picture
            return;
        }
        RelayToAll(blob, senderSlot);
    }
    std::string picture(reinterpret_cast<const char*>(blob.data() + kBlobHead), len);
    // A picture applied while this peer draws would erase the stroke under its pen: it waits for the stroke to end.
    if (W::IsActive(b->surface) || b->dirtyLocal) {
        b->pending = std::move(picture);
        b->pendingLen = len;
        b->hasPending = true;
        return;
    }
    Apply(*b, picture, len, senderSlot);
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
    g_watchLive = false;
    g_boards.clear();
    g_lastSize.clear();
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

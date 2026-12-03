// coop/interactables/window_dirt_sync.cpp -- see coop/interactables/window_dirt_sync.h.
//
// 0.9.0n. d_window_C's begin play sets a 120 s looping timer on `dirtify`, which runs `dirty`: a splotch of
// mat_cleanbrush_glassdirt at a random place, size and angle, refused while a stroke session (`cv`) is open or a
// signal plays. getCode encodes the render target (TextureRenderTarget2DToBytes, format 2, quality 90); the gamemode
// saves it as the save slot's `windowShitBytes` and its load hands it to setCode. The timer's call reaches `dirtify`
// through ProcessEvent, where a watch sees it. The splotch and every carried dab cross on the stroke lane; this lane
// carries what they cannot: a joiner's whole picture, and the tiles a dab no message carries touched.

#include "coop/interactables/window_dirt_sync.h"

#include "coop/interactables/window_stroke_sync.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/window_canvas.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <chrono>
#include <cstdint>
#include <cstring>
#include <map>
#include <vector>

namespace coop::window_dirt_sync {
namespace {

namespace N  = coop::net;
namespace sg = ue_wrap::script_gate;
namespace WC = ue_wrap::window_canvas;
namespace BC = coop::blob_chunks;

UE_FACT_FN(kRowDirtify, "window_dirt_sync", L"d_window_C", L"dirtify", Declared);
constexpr int kTag = 0x57445301;  // 'WDS'

constexpr size_t kHead = 12;              // [part][parts][0][0][u32 id][u32 total]
constexpr size_t kPart = 50000;           // a part's picture bytes: one blob
constexpr size_t kMaxTotal = 32 * kPart;  // the window's picture is far under this
static_assert(kHead + kPart <= BC::MaxBlobBytes(), "a picture's part must fit one blob");
constexpr uint64_t kDabsQuietMs = 1500;    // the host sends once the uncarried dabs on its window stop this long
constexpr int32_t kTile = 128;             // a tile's edge: the window's 1645x512 is 13 by 4 tiles
constexpr size_t kTileHead = 8;            // [u16 x][u16 y][u16 w][u16 h]
constexpr uint64_t kSendGapMs = 1000;
constexpr uint64_t kOwnQuietMs = 600;      // a client applies once its own player's dabs stop this long
const auto kTtl = std::chrono::seconds(20);

N::Session* g_session = nullptr;
bool g_watched = false, g_settled = false;

// HOST
bool g_pending = false;
uint64_t g_lastDabAt = 0, g_lastSentAt = 0;
struct Rect {
    float x, y, w, h;
};
std::vector<Rect> g_changed;   // places a dab no message carries drew since the last send
uint32_t g_nextId = 1, g_blobSeq = 1;
uint32_t g_sends = 0, g_splotches = 0, g_tilesSent = 0;
size_t g_tileBytes = 0;

// CLIENT
BC::Assembler g_asm, g_asmTile;
std::chrono::steady_clock::time_point g_nextSweep{};
struct Parts {
    uint32_t total = 0;
    uint8_t parts = 0;
    std::map<uint8_t, std::vector<uint8_t>> got;
};
std::map<uint32_t, Parts> g_parts;  // by picture id
// The host's pictures and tiles not yet drawn, in arrival order; a whole picture drops every one before it.
struct Held {
    bool whole = false;
    int32_t x = 0, y = 0, w = 0, h = 0;
    std::vector<uint8_t> bytes;
};
std::vector<Held> g_held;
constexpr size_t kMaxHeld = 128;
uint64_t g_ownDabs = 0, g_ownDabAt = 0;
uint32_t g_refused = 0, g_shown = 0, g_tilesShown = 0;

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }
uint64_t NowMs() { return ::GetTickCount64(); }

uint32_t Fnv(const std::vector<uint8_t>& b) {
    uint32_t h = 2166136261u;
    for (uint8_t c : b) h = (h ^ c) * 16777619u;
    return h;
}

void Put32(std::vector<uint8_t>& b, size_t at, uint32_t v) { std::memcpy(b.data() + at, &v, 4); }
uint32_t Get32(const std::vector<uint8_t>& b, size_t at) {
    uint32_t v = 0;
    std::memcpy(&v, b.data() + at, 4);
    return v;
}

bool SendPicture(const std::vector<uint8_t>& pic, int slot) {
    if (pic.empty() || pic.size() > kMaxTotal) return false;
    const size_t parts = (pic.size() + kPart - 1) / kPart;
    const uint32_t id = g_nextId++;
    bool ok = true;
    for (size_t i = 0; i < parts; ++i) {
        const size_t from = i * kPart, n = pic.size() - from < kPart ? pic.size() - from : kPart;
        std::vector<uint8_t> blob(kHead + n, 0);
        blob[0] = static_cast<uint8_t>(i);
        blob[1] = static_cast<uint8_t>(parts);
        Put32(blob, 4, id);
        Put32(blob, 8, static_cast<uint32_t>(pic.size()));
        std::memcpy(blob.data() + kHead, pic.data() + from, n);
        ok = (slot >= 0 ? BC::SendBlobToSlot(g_session, slot, N::ReliableKind::WindowImage, g_blobSeq++, blob)
                        : BC::SendBlob(g_session, N::ReliableKind::WindowImage, g_blobSeq++, blob)) && ok;
    }
    return ok;
}

// CLIENT: the timer's splotch is the host's to draw.
sg::Verdict OnDirtifyPre(const sg::Call&) {
    if (!IsClient()) return sg::Verdict::Run;
    if (++g_refused <= 3 || g_refused % 20 == 0)
        UE_LOGI("window_dirt_sync: CLIENT its window's dirt splotch refused (#%u) -- the host's picture brings dirt",
                g_refused);
    return sg::Verdict::Cancel;
}

// HOST: a splotch drew (it crosses as a WindowSplotch).
void OnDirtifyPost(const sg::Call&) {
    if (IsHost()) ++g_splotches;
}

bool AnyClientReady() {
    for (int slot = 1; slot < static_cast<int>(N::kMaxPeers); ++slot)
        if (g_session->IsSlotWorldReady(slot)) return true;
    return false;
}

// HOST: the window's whole picture to every client.
void SendWhole(void* win) {
    std::vector<uint8_t> pic;
    if (!WC::ReadImage(win, pic)) {
        UE_LOGW("window_dirt_sync: HOST the window's picture did not read -- trying again in 1 s");
        g_pending = true;
        return;
    }
    const bool ok = SendPicture(pic, -1);
    ++g_sends;
    UE_LOGI("window_dirt_sync: HOST sent its window's whole picture (%zu bytes, sent=%d)", pic.size(), ok ? 1 : 0);
}

void HostTick(uint64_t now) {
    if (!g_pending || now < g_lastDabAt + kDabsQuietMs || now < g_lastSentAt + kSendGapMs) return;
    void* const win = coop::window_stroke_sync::Window();
    int32_t tw = 0, th = 0;
    if (!win || WC::SessionOpen(win) || !AnyClientReady() || !WC::TargetSize(win, tw, th)) return;
    g_lastSentAt = now;
    g_pending = false;
    // The tiles the changed places touch.
    const int32_t cols = (tw + kTile - 1) / kTile, rows = (th + kTile - 1) / kTile;
    std::vector<uint8_t> marked(static_cast<size_t>(cols * rows), 0);
    for (const Rect& r : g_changed) {
        const int32_t c0 = static_cast<int32_t>(r.x) / kTile, r0 = static_cast<int32_t>(r.y) / kTile;
        const int32_t c1 = static_cast<int32_t>(r.x + r.w) / kTile, r1 = static_cast<int32_t>(r.y + r.h) / kTile;
        for (int32_t c = c0 < 0 ? 0 : c0; c <= c1 && c < cols; ++c)
            for (int32_t rr = r0 < 0 ? 0 : r0; rr <= r1 && rr < rows; ++rr) marked[static_cast<size_t>(rr * cols + c)] = 1;
    }
    g_changed.clear();
    size_t count = 0;
    for (uint8_t m : marked) count += m;
    if (count == 0) return;
    if (count * 2 > marked.size()) {   // most of the window: the whole picture costs less than its tiles
        SendWhole(win);
        return;
    }
    size_t bytes = 0, sent = 0;
    for (int32_t rr = 0; rr < rows; ++rr)
        for (int32_t c = 0; c < cols; ++c) {
            if (!marked[static_cast<size_t>(rr * cols + c)]) continue;
            const int32_t x = c * kTile, y = rr * kTile;
            const int32_t w = x + kTile > tw ? tw - x : kTile, h = y + kTile > th ? th - y : kTile;
            std::vector<uint8_t> jpeg;
            if (!WC::ReadTile(win, x, y, w, h, jpeg)) {
                UE_LOGW("window_dirt_sync: HOST tile (%d,%d) did not read -- the whole picture goes instead", x, y);
                SendWhole(win);
                return;
            }
            std::vector<uint8_t> blob(kTileHead + jpeg.size());
            const uint16_t head[4] = {static_cast<uint16_t>(x), static_cast<uint16_t>(y), static_cast<uint16_t>(w),
                                      static_cast<uint16_t>(h)};
            std::memcpy(blob.data(), head, kTileHead);
            std::memcpy(blob.data() + kTileHead, jpeg.data(), jpeg.size());
            if (!BC::FitsWire(blob) || !BC::SendBlob(g_session, N::ReliableKind::WindowTile, g_blobSeq++, blob)) continue;
            bytes += jpeg.size();
            ++sent;
        }
    g_tilesSent += static_cast<uint32_t>(sent);
    g_tileBytes += bytes;
    UE_LOGI("window_dirt_sync: HOST sent %zu of its window's tiles (%zu bytes)", sent, bytes);
}

void Hold(Held&& h) {
    if (h.whole) g_held.clear();
    if (g_held.size() >= kMaxHeld) g_held.erase(g_held.begin());
    g_held.push_back(std::move(h));
}

void ClientTick(uint64_t now) {
    const uint64_t own = coop::window_stroke_sync::DabsDrawn(true);
    if (own != g_ownDabs) {
        g_ownDabs = own;
        g_ownDabAt = now;
    }
    if (g_held.empty() || now < g_ownDabAt + kOwnQuietMs) return;
    void* const win = coop::window_stroke_sync::Window();
    if (!win || WC::SessionOpen(win)) return;
    // Up to eight a tick, in order; a draw that fails (a signal playing, the window not ready) waits for the next.
    for (int n = 0; n < 8 && !g_held.empty(); ++n) {
        const Held& h = g_held.front();
        const bool ok = h.whole ? WC::DrawImage(win, h.bytes) : WC::DrawImageAt(win, h.bytes, h.x, h.y, h.w, h.h);
        if (!ok) return;
        if (h.whole) {
            ++g_shown;
            UE_LOGI("window_dirt_sync: CLIENT its window shows the host's picture (%zu bytes, hash %08x)", h.bytes.size(),
                    Fnv(h.bytes));
        } else if (++g_tilesShown <= 8) {
            UE_LOGI("window_dirt_sync: CLIENT its window shows the host's tile (%d,%d %dx%d, %zu bytes)", h.x, h.y, h.w,
                    h.h, h.bytes.size());
        }
        g_held.erase(g_held.begin());
    }
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    if (!sg::WatchName(kRowDirtify, kTag, &OnDirtifyPre, &OnDirtifyPost))
        UE_LOGE("window_dirt_sync: the watch on the window's dirtify was refused");
}

void Tick() {
    if (g_watched && !g_settled) {
        sg::ResolvePendingNames();
        if (sg::NameWatchSettled(kRowDirtify, kTag)) {
            g_settled = true;
            if (sg::NameWatchLive(kRowDirtify, kTag)) UE_LOGI("window_dirt_sync: the watch on the window's dirtify is live");
            else UE_LOGE("window_dirt_sync: the watch on dirtify is not live -- each peer's window dirties on its own");
        }
    }
    if (!g_session || !g_session->connected()) return;
    const uint64_t now = NowMs();
    if (IsHost()) HostTick(now);
    else if (IsClient()) ClientTick(now);
    const auto t = std::chrono::steady_clock::now();
    if (t >= g_nextSweep) {
        g_nextSweep = t + std::chrono::seconds(1);
        if (!g_asm.Idle()) g_asm.Sweep(t, kTtl);
        if (!g_asmTile.Idle()) g_asmTile.Sweep(t, kTtl);
    }
}

void MarkChanged(float x, float y, float w, float h) {
    if (!IsHost() || !(w > 0.f) || !(h > 0.f) || g_changed.size() >= 1024) return;
    g_changed.push_back(Rect{x, y, w, h});
    g_lastDabAt = NowMs();
    g_pending = true;
}

void OnTileChunk(const N::BlobChunkPayload& chunk, int senderPeerSlot) {
    if (senderPeerSlot != 0 || !IsClient()) return;  // the host's alone
    std::vector<uint8_t> blob;
    if (!g_asmTile.OnChunk(chunk, 0, blob)) return;
    if (blob.size() <= kTileHead) return;
    uint16_t head[4];
    std::memcpy(head, blob.data(), kTileHead);
    if (head[2] == 0 || head[3] == 0 || head[2] > 512 || head[3] > 512 || head[0] > 4096 || head[1] > 4096) {
        UE_LOGW("window_dirt_sync: a tile (%u,%u %ux%u) malformed -- dropping", head[0], head[1], head[2], head[3]);
        return;
    }
    Held h;
    h.x = head[0];
    h.y = head[1];
    h.w = head[2];
    h.h = head[3];
    h.bytes.assign(blob.begin() + kTileHead, blob.end());
    Hold(std::move(h));
}

void OnChunk(const N::BlobChunkPayload& chunk, int senderPeerSlot) {
    if (senderPeerSlot != 0 || !IsClient()) return;  // the host's alone
    std::vector<uint8_t> blob;
    if (!g_asm.OnChunk(chunk, 0, blob)) return;
    if (blob.size() <= kHead || blob.size() > kHead + kPart) {
        UE_LOGW("window_dirt_sync: a picture's part of %zu bytes -- dropping", blob.size());
        return;
    }
    const uint8_t part = blob[0], parts = blob[1];
    const uint32_t id = Get32(blob, 4), total = Get32(blob, 8);
    if (parts == 0 || part >= parts || total == 0 || total > kMaxTotal || parts != (total + kPart - 1) / kPart) {
        UE_LOGW("window_dirt_sync: a picture's part (%u of %u, %u bytes) malformed -- dropping", part, parts, total);
        return;
    }
    Parts& p = g_parts[id];
    p.total = total;
    p.parts = parts;
    p.got[part].assign(blob.begin() + kHead, blob.end());
    if (p.got.size() < parts) return;
    std::vector<uint8_t> pic;
    pic.reserve(total);
    for (auto& kv : p.got) pic.insert(pic.end(), kv.second.begin(), kv.second.end());
    // An older picture whose parts are still held is superseded by this one.
    g_parts.erase(g_parts.begin(), g_parts.upper_bound(id));
    if (pic.size() != total) {
        UE_LOGW("window_dirt_sync: a picture of %zu bytes where %u were named -- dropping", pic.size(), total);
        return;
    }
    Held h;
    h.whole = true;
    h.bytes.swap(pic);
    Hold(std::move(h));
}

void SendJoinSnapshotForSlot(int slot) {
    if (!IsHost() || slot <= 0) return;
    void* const win = coop::window_stroke_sync::Window();
    std::vector<uint8_t> pic;
    if (!win || !WC::ReadImage(win, pic)) {
        UE_LOGW("window_dirt_sync: HOST the window's picture did not read for joining slot %d", slot);
        return;
    }
    const bool ok = SendPicture(pic, slot);
    UE_LOGI("window_dirt_sync: HOST sent its window's picture (%zu bytes) to joining slot %d (ok=%d)", pic.size(), slot,
            ok ? 1 : 0);
}

void OnDisconnect() {
    if (g_sends || g_splotches || g_refused || g_shown || g_tilesSent || g_tilesShown)
        UE_LOGI("window_dirt_sync: session end -- host splotches %u, whole pictures sent %u, tiles sent %u (%zu bytes); "
                "client splotches refused %u, pictures shown %u, tiles shown %u", g_splotches, g_sends, g_tilesSent,
                g_tileBytes, g_refused, g_shown, g_tilesShown);
    g_pending = false;
    g_lastDabAt = g_lastSentAt = g_ownDabs = g_ownDabAt = 0;
    g_changed.clear();
    g_sends = g_splotches = g_refused = g_shown = g_tilesSent = g_tilesShown = 0;
    g_tileBytes = 0;
    g_parts.clear();
    g_held.clear();
    g_asm.Clear();
    g_asmTile.Clear();
}

}  // namespace coop::window_dirt_sync

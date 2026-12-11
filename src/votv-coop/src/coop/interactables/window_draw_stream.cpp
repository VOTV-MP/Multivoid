// coop/interactables/window_draw_stream.cpp -- see coop/interactables/window_draw_stream.h. The stream's two ends: the host's numbered draws
// sent from Tick and a client's intents and replay, beside the window singleton the shared scan finds. The hook that reads the draws
// is window_draw_hook.cpp.

#include "coop/interactables/window_draw_stream.h"
#include "window_draw_stream_detail.h"

#include "coop/config/config.h"
#include "coop/element/object_scan_hub.h"
#include "coop/element/portable_identity.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/window_canvas.h"
#include "ue_wrap/engine/world_identity.h"

#include <atomic>
#include <cstdint>
#include <deque>
#include <string>
#include <utility>
#include <vector>

namespace coop::window_draw_stream {

namespace detail {
std::atomic<coop::net::Session*> g_session{nullptr};
int                     g_applyDepth = 0;
uint8_t                 g_replayOrigin = 0;
uint16_t                g_replayClientSeq = 0;
std::vector<HostDraw>   g_hostOut;
std::vector<Intent>     g_intentOut;
std::vector<Prediction> g_predicted;
uint32_t                g_hostSeq = 0;
uint16_t                g_nextClientSeq = 1;
uint32_t                g_foreignApplied = 0;
uint64_t                g_cancelled = 0, g_dirtifyRefused = 0, g_hostLost = 0, g_unreadOpac = 0;

bool IsHost() {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == coop::net::Role::Host;
}
bool IsClient() {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == coop::net::Role::Client;
}
}  // namespace detail

namespace {

namespace R  = ue_wrap::reflection;
namespace WC = ue_wrap::window_canvas;
namespace N  = coop::net;

// The client's inbound draws wait here for the window to be present and no signal to play; the host's intents likewise. A dab is
// a few hundred bytes of work, so the bound is minutes of wiping and never reached in play.
constexpr size_t kMaxQueued = 1024;
// Draws replayed per tick. A peer wiping flat out produces four a second, a full session of sixteen sixty-four;
// eight a tick is several hundred a second, so a backlog drains in well under a second and no frame
// pays for more than eight canvas draws.
constexpr int kDrainPerTick = 8;

bool Verbose() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::window_stroke_log);
    return s;
}
// The drill's reds: the host sends no draw at all, and (once) leaves one draw out of one client's copy.
bool StreamOff() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::window_stream_off);
    return s;
}
// The drill's other reds: a client that sees a gap asks for nothing, and a joiner's draws are not held for its picture.
bool GapWantOff() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::window_gap_want_off);
    return s;
}
bool JoinHoldOff() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::window_join_hold_off);
    return s;
}
bool DropOne() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::window_drop_one);
    return s;
}

int  g_resolveRetry = 0;           // frames left before the next resolve attempt (GT only)
bool g_dropDone = false;

struct HostIntent {
    uint8_t slot;
    N::WindowStrokePayload p;
};
std::deque<HostIntent>        g_intents;   // HOST
std::deque<N::WindowDrawPayload> g_inbound;   // CLIENT

uint64_t g_sent = 0, g_applied = 0, g_echoSkipped = 0, g_reordered = 0, g_wrongKey = 0, g_intentsRefused = 0, g_sendFailed = 0;
uint64_t g_pictures = 0, g_devDropped = 0, g_heldDraws = 0;
uint32_t g_lastSeq = 0;
// CLIENT: pictures that landed below a draw already drawn, and the first one's two positions.
uint64_t g_pictureRegressions = 0;
uint32_t g_regressedFrom = 0, g_regressedTo = 0;
// CLIENT: the picture is awaited -- a joiner from its start, a peer that saw a gap or overflowed its queue -- and every draw of the stream
// parks until it has landed. g_expect is the seq the stream must carry next.
bool g_awaiting = true;
uint32_t g_expect = 0;
uint64_t g_awaitSinceMs = 0, g_lastWantMs = 0;
bool g_wantNow = false;   // a gap or an overflow: ask as soon as the pacing allows
uint64_t g_gaps = 0, g_wantsSent = 0, g_wantsSuppressed = 0, g_staleDraws = 0, g_parkedDropped = 0;
// The least gap between two asks, and how long a joiner waits for the picture the host pushes before it asks.
constexpr uint64_t kWantGapMs = 5000;
constexpr uint64_t kWantAfterMs = 15000;

bool Newer(uint32_t a, uint32_t b) { return static_cast<int32_t>(a - b) > 0; }

// ---- the window singleton, found by the shared scan ----
void*    g_window = nullptr;
int32_t  g_windowIdx = -1;
uint32_t g_windowGen = 0;
uint64_t g_windowKey = 0;
void*    g_scanFound = nullptr;
int32_t  g_scanIdx = -1;

void HubPassBegin(void*, bool) { g_scanFound = nullptr; g_scanIdx = -1; }

void HubMatch(void*, void* obj) {
    if (R::NameStartsWith(R::NameOf(obj), L"Default__") || !R::IsLive(obj)) return;
    g_scanFound = obj;
    g_scanIdx = R::InternalIndexOf(obj);
}

size_t HubPassComplete(void*, bool isFull, uint32_t worldGen) {
    const void* before = g_window;
    if (g_scanFound) {
        g_window = g_scanFound;
        g_windowIdx = g_scanIdx;
    } else if (isFull || !R::IsLiveByIndex(g_window, g_windowIdx)) {
        g_window = nullptr;
        g_windowIdx = -1;
    }
    g_windowGen = worldGen;
    if (g_window != before) {
        g_windowKey = 0;   // WindowKey() reads it again from the new window's identity
        UE_LOGI("window_draw_stream: window %p (world gen %u)", g_window, worldGen);
    }
    return g_window ? 1 : 0;
}

void RegisterWithScanHub() {
    static bool sDone = false;
    if (sDone) return;
    sDone = true;
    coop::element::scan_hub::Register(coop::element::scan_hub::Consumer{
        "window_draw_stream", nullptr, &WC::EnsureResolved, &WC::IsWindow,
        &HubPassBegin, &HubMatch, &HubPassComplete, /*settleScans*/ 15});
}

void* ResolveWindow() {
    if (g_windowGen != ue_wrap::world_identity::Generation()) return nullptr;
    return R::IsLiveByIndex(g_window, g_windowIdx) ? g_window : nullptr;
}

// The window's key: the hash of its portable identity, the same on every peer of one world.
uint64_t KeyOfWindow() {
    if (g_windowKey != 0) return g_windowKey;
    void* const w = ResolveWindow();
    if (!w) return 0;
    const std::wstring identity = coop::element::PortableIdentity(w);
    if (!identity.empty()) g_windowKey = coop::element::IdentityHash(identity);
    return g_windowKey;
}

bool AnyClientReady(N::Session* s) {
    for (int slot = 1; slot < N::kMaxPeers; ++slot)
        if (s->IsSlotWorldReady(slot)) return true;
    return false;
}

// ---- HOST ----

// The host's numbered draws, to every world-ready client in seq order.
void SendHostDraws(N::Session* s) {
    if (detail::g_hostOut.empty()) return;
    if (StreamOff() || !AnyClientReady(s)) {   // nobody to tell (a joiner is brought up by its picture), or the drill's red
        detail::g_hostOut.clear();
        return;
    }
    const uint64_t key = KeyOfWindow();
    for (const detail::HostDraw& h : detail::g_hostOut) {
        N::WindowDrawPayload p{};
        p.seq = h.seq;
        p.key = key;
        p.originSlot = h.d.origin;
        p.clientSeq = h.d.clientSeq;
        p.brush = h.d.brush;
        p.x = h.d.x;
        p.y = h.d.y;
        p.w = h.d.w;
        p.h = h.d.h;
        p.rot = h.d.rot;
        p.opac = h.d.opac;
        p.col = h.d.col;
        int skip = -1;
        bool leftOut = false;
        if (DropOne() && !g_dropDone) {   // the drill's gap arm: one draw is left out of the first world-ready client's copy
            for (int slot = 1; slot < N::kMaxPeers && skip < 0; ++slot)
                if (s->IsSlotWorldReady(slot)) skip = slot;
            g_dropDone = true;
            leftOut = true;
            UE_LOGI("window_draw_stream: [dev] draw seq %u left out of slot %d's copy", h.seq, skip);
        }
        if (!s->SendReliable(N::ReliableKind::WindowDraw, &p, sizeof(p), skip)) {
            // With one client the left-out draw has no other recipient, so the session reports it unsent: that is the knob's doing.
            if (leftOut) ++g_devDropped;
            else ++g_sendFailed;
            continue;
        }
        ++g_sent;
        if (Verbose() || g_sent <= 3 || g_sent % 200 == 0)
            UE_LOGI("window_draw_stream: sent seq %u brush %u at (%.1f,%.1f) %.0fx%.0f rot=%.1f opac=%.2f from slot %u",
                    p.seq, static_cast<unsigned>(p.brush), p.x, p.y, p.w, p.h, p.rot, p.opac, static_cast<unsigned>(p.originSlot));
    }
    detail::g_hostOut.clear();
}

// A client's dab is drawn on the host's window through its own canvas session; the hook numbers the draw and the Tick sends it.
void DrainIntents() {
    static bool s_saidHeld = false, s_saidUnnumbered = false;
    if (g_intents.empty()) return;
    void* const win = ResolveWindow();
    const bool signalPlaying = win && WC::IsSignalPlaying();
    if (!win || signalPlaying) {
        // Held, not dropped: the dabs wait in the queue for the window or for the signal to end. Said once per hold.
        if (!s_saidHeld) {
            s_saidHeld = true;
            UE_LOGI("window_draw_stream: HOST holds %zu client dab(s): %s", g_intents.size(),
                    win ? "a signal is playing, the game's own draw refuses" : "the window is not resolved");
        }
        return;
    }
    s_saidHeld = false;
    for (int drawn = 0; drawn < kDrainPerTick && !g_intents.empty(); ++drawn) {
        const HostIntent in = g_intents.front();
        g_intents.pop_front();
        WC::Dab dab;
        dab.x = in.p.x;
        dab.y = in.p.y;
        dab.w = dab.h = in.p.size;
        dab.opac = in.p.opac;
        dab.col = in.p.col;
        detail::g_replayOrigin = in.slot;
        detail::g_replayClientSeq = in.p.clientSeq;
        const uint32_t numberedBefore = detail::g_hostSeq;
        ++detail::g_applyDepth;
        const bool ok = WC::DrawDab(win, dab);
        --detail::g_applyDepth;
        detail::g_replayOrigin = 0;
        detail::g_replayClientSeq = 0;
        if (ok && detail::g_hostSeq == numberedBefore && !s_saidUnnumbered) {
            // The draw ran and the pre hook numbered nothing, so no client would ever get it: said once.
            s_saidUnnumbered = true;
            UE_LOGW("window_draw_stream: HOST replayed slot %u's dab #%u and the draw hook numbered no draw -- it is not streamed",
                    static_cast<unsigned>(in.slot), static_cast<unsigned>(in.p.clientSeq));
        }
        if (!ok) {
            // One attempt, not one per queued dab: a draw fails because something it needs did not
            // resolve, and that answer will not differ for the dab behind it in the same frame.
            UE_LOGW("window_draw_stream: HOST replay of slot %u's dab failed at (%.1f,%.1f) -- holding the rest for next tick",
                    static_cast<unsigned>(in.slot), dab.x, dab.y);
            return;
        }
        ++g_applied;
    }
}

// ---- CLIENT ----

void SendIntents(N::Session* s) {
    if (detail::g_intentOut.empty()) return;
    for (const detail::Intent& in : detail::g_intentOut) {
        N::WindowStrokePayload p{};
        p.x = in.x;
        p.y = in.y;
        p.size = in.size;
        p.opac = in.opac;
        p.col = in.col;
        p.clientSeq = in.clientSeq;
        if (!s->SendReliable(N::ReliableKind::WindowStroke, &p, sizeof(p))) {
            ++g_sendFailed;
            continue;
        }
        ++g_sent;
        if (Verbose() || g_sent <= 3 || g_sent % 200 == 0)
            UE_LOGI("window_draw_stream: sent dab #%u at (%.1f,%.1f) size=%.0f opac=%.2f col=%.2f", static_cast<unsigned>(p.clientSeq),
                    p.x, p.y, p.size, p.opac, p.col);
    }
    detail::g_intentOut.clear();
}

// Whether the draw is this client's own predicted dab coming back: still on its canvas, so it is not drawn twice.
bool TakeOwnEcho(const N::WindowDrawPayload& e) {
    if (e.originSlot == 0 || e.originSlot != coop::players::Registry::Get().LocalPeerId()) return false;
    for (size_t i = 0; i < detail::g_predicted.size(); ++i) {
        if (detail::g_predicted[i].clientSeq != e.clientSeq) continue;
        if (detail::g_foreignApplied != detail::g_predicted[i].foreignAtDraw) ++g_reordered;
        detail::g_predicted.erase(detail::g_predicted.begin() + static_cast<std::ptrdiff_t>(i));
        return true;
    }
    return false;
}

// The stream is behind: park everything and ask for the picture, as soon as the pacing allows.
void BeginAwait(const char* why) {
    if (!g_awaiting) {
        g_awaiting = true;
        g_awaitSinceMs = coop::net::NowMs();
    }
    g_wantNow = true;
    UE_LOGI("window_draw_stream: the stream is behind (%s) -- draws park until the picture lands", why);
}

void SendWantIfDue(N::Session* s) {
    if (!g_awaiting) return;
    const uint64_t now = coop::net::NowMs();
    if (g_awaitSinceMs == 0) g_awaitSinceMs = now;
    // A joiner is pushed its picture at its world-ready edge; it asks only when that never came.
    const bool stuck = now - g_awaitSinceMs >= kWantAfterMs && (g_lastWantMs == 0 || now - g_lastWantMs >= kWantAfterMs);
    if (!g_wantNow && !stuck) return;
    if (g_lastWantMs != 0 && now - g_lastWantMs < kWantGapMs) return;
    if (GapWantOff()) {   // the drill's red
        if (++g_wantsSuppressed == 1) UE_LOGI("window_draw_stream: [dev] the ask for the picture is not sent (window_gap_want_off)");
        g_wantNow = false;
        return;
    }
    const uint64_t key = KeyOfWindow();
    if (key == 0) return;
    N::WindowWantPayload p{};
    p.key = key;
    if (!s->SendReliable(N::ReliableKind::WindowWant, &p, sizeof(p))) return;
    ++g_wantsSent;
    g_lastWantMs = now;
    g_wantNow = false;
    UE_LOGI("window_draw_stream: asked the host for the window's picture (#%llu)", static_cast<unsigned long long>(g_wantsSent));
}

void ApplyInbound() {
    if (g_awaiting && !JoinHoldOff()) return;   // parked until the picture lands
    if (g_inbound.empty()) return;
    void* const win = ResolveWindow();
    if (!win || WC::IsSignalPlaying()) return;
    // A budget, because the queue really does fill: while the window is unresolved or a signal is playing, nothing leaves it,
    // and a signal playing is ordinary play. A draw costs a canvas open, two scalar writes and a draw -- six engine
    // dispatches -- so draining a full queue in one frame would spend some fifteen hundred of them in that frame.
    for (int drawn = 0; drawn < kDrainPerTick && !g_inbound.empty(); ++drawn) {
        const N::WindowDrawPayload e = g_inbound.front();
        g_inbound.pop_front();
        if (TakeOwnEcho(e)) {
            g_lastSeq = e.seq;
            ++g_echoSkipped;
            --drawn;   // a skip draws nothing
            continue;
        }
        WC::Dab dab;
        dab.x = e.x;
        dab.y = e.y;
        dab.w = e.w;
        dab.h = e.h;
        dab.rot = e.rot;
        dab.opac = e.opac;
        dab.col = e.col;
        dab.splotch = e.brush == 0;
        ++detail::g_applyDepth;
        const bool ok = WC::DrawDab(win, dab);
        --detail::g_applyDepth;
        if (!ok) {
            UE_LOGW("window_draw_stream: replay of seq %u failed at (%.1f,%.1f) -- holding the rest for next tick", e.seq, dab.x, dab.y);
            return;
        }
        ++detail::g_foreignApplied;
        g_lastSeq = e.seq;
        ++g_applied;
        if (Verbose() || g_applied <= 3 || g_applied % 200 == 0)
            UE_LOGI("window_draw_stream: applied seq %u brush %u at (%.1f,%.1f) %.0fx%.0f rot=%.1f opac=%.2f", e.seq,
                    static_cast<unsigned>(e.brush), dab.x, dab.y, dab.w, dab.h, dab.rot, dab.opac);
    }
}

void ClearQueues() {
    detail::g_hostOut.clear();
    detail::g_intentOut.clear();
    detail::g_predicted.clear();
    g_intents.clear();
    g_inbound.clear();
}

}  // namespace

void Install(coop::net::Session* session) {
    detail::g_session.store(session, std::memory_order_release);
    RegisterWithScanHub();
}

void* Window() { return ResolveWindow(); }

uint64_t WindowKey() { return KeyOfWindow(); }

bool AwaitingPicture() { return g_awaiting && detail::IsClient(); }

void OnPictureApplied(uint32_t seq) {
    // A picture is taken after every draw the host had sent, so one at a position below a draw already drawn here overwrites that draw:
    // never a normal path (a draw drawn ahead of its picture, as the join hold-off red does).
    if (Newer(g_lastSeq, seq) && ++g_pictureRegressions == 1) {
        g_regressedFrom = g_lastSeq;
        g_regressedTo = seq;
        UE_LOGW("window_draw_stream: the picture at stream position %u overwrote draws %u..%u already drawn", seq, seq + 1, g_lastSeq);
    }
    g_lastSeq = seq;
    detail::g_predicted.clear();   // the picture replaced what the canvas held: a dab drawn before it is drawn again from its echo
    ++g_pictures;
    g_wantNow = false;
    g_expect = seq + 1;
    if (JoinHoldOff()) {   // the drill's red: what was queued is drawn over the picture as it stands
        g_awaiting = false;
        return;
    }
    // The draws parked meanwhile: those the picture already holds go, the rest follow in order. A hole in them (a queue that overflowed)
    // is another gap: the picture is asked for again.
    std::deque<N::WindowDrawPayload> keep;
    bool hole = false;
    for (const N::WindowDrawPayload& e : g_inbound) {
        if (!Newer(e.seq, seq)) {
            ++g_parkedDropped;
            continue;
        }
        if (e.seq != g_expect) {
            hole = true;
            break;
        }
        g_expect = e.seq + 1;
        keep.push_back(e);
    }
    if (hole) {
        g_inbound.clear();
        ++g_gaps;
        g_awaiting = true;
        BeginAwait("a hole in the draws parked behind the picture");
    } else {
        g_inbound.swap(keep);
        g_awaiting = false;
    }
    UE_LOGI("window_draw_stream: the picture landed at stream position %u (%zu draws parked behind it)", seq, g_inbound.size());
}

void OnIntent(const coop::net::WindowStrokePayload& payload, uint8_t senderPeerSlot) {
    static bool s_saidRefused = false, s_saidFirst = false;
    if (!detail::IsHost() || senderPeerSlot == 0 || senderPeerSlot >= N::kMaxPeers) {
        if (!s_saidRefused) {
            s_saidRefused = true;
            UE_LOGW("window_draw_stream: a client dab #%u from slot %u is refused: %s", static_cast<unsigned>(payload.clientSeq),
                    static_cast<unsigned>(senderPeerSlot), detail::IsHost() ? "the sender is no seated client" : "this peer is not the host");
        }
        return;
    }
    if (g_intents.size() >= kMaxQueued) {
        g_intents.pop_front();
        if (++g_intentsRefused == 1)
            UE_LOGW("window_draw_stream: HOST has %zu client dabs queued: the oldest is dropped", kMaxQueued);
    }
    g_intents.push_back(HostIntent{senderPeerSlot, payload});
    if (Verbose() || !s_saidFirst) {
        s_saidFirst = true;
        UE_LOGI("window_draw_stream: HOST received dab #%u (%.1f,%.1f) from slot %u", static_cast<unsigned>(payload.clientSeq),
                payload.x, payload.y, static_cast<unsigned>(senderPeerSlot));
    }
}

void OnDraw(const coop::net::WindowDrawPayload& payload) {
    if (!detail::IsClient()) return;
    const uint64_t mine = WindowKey();
    if (mine == 0 || payload.key != mine) {
        ++g_wrongKey;
        return;
    }
    // Held while the picture is awaited (the red: not held, and the stream's order unchecked). In stream, each draw is the one after the last.
    if (g_awaiting) ++g_heldDraws;
    else {
        if (Newer(g_expect, payload.seq)) {
            ++g_staleDraws;   // a draw the stream already carried
            return;
        }
        if (payload.seq != g_expect) {
            ++g_gaps;
            BeginAwait("a gap in the seq");   // this draw is not queued: the picture, taken after it, holds it
            return;
        }
        g_expect = payload.seq + 1;
    }
    if (g_inbound.size() >= kMaxQueued) {   // no draw expires; a queue this long asks for the picture instead
        g_inbound.clear();
        BeginAwait("the queue is full");
        return;
    }
    g_inbound.push_back(payload);
}

bool AcceptsPicture() { return g_awaiting; }

bool Settled() {
    if (detail::IsHost()) return detail::g_hostOut.empty() && g_intents.empty();
    return !g_awaiting && g_inbound.empty() && detail::g_intentOut.empty();
}

void Tick() {
    auto* s = detail::g_session.load(std::memory_order_acquire);
    const bool connected = s && s->connected();
    // The resolve walks three classes and two functions, and a miss is not memoised, so a world
    // without the bay window would pay those walks every frame. Sixty frames between tries, the
    // shape the neighbouring installs use; the first success latches inside EnsureResolved.
    if (g_resolveRetry > 0) { --g_resolveRetry; return; }
    if (!WC::EnsureResolved()) {
        g_resolveRetry = 60;
        return;
    }
    RegisterWithScanHub();
    // EnsureHook is idempotent, so a failure is retried rather than latched: it fails when the Func slot reads null, the table is
    // full or the draw read has not resolved yet. Without the retry one bad tick left the lane dead for the process.
    if (!detail::EnsureHook(connected)) {
        g_resolveRetry = 60;
        static bool s_saidFailed = false;
        if (!s_saidFailed) {
            s_saidFailed = true;
            UE_LOGW("window_draw_stream: K2_DrawMaterial pre-hook FAILED -- retrying; no draw on the window will be seen until it installs");
        }
        return;
    }
    detail::EnsureDirtifyWatch();
    // The hook sits on a native the game draws through with no session at all, so it is armed only while there is one: disarmed,
    // the forwarder pays one load and a branch and never reads the call.
    detail::ArmHook(connected);
    if (!connected) {
        ClearQueues();
        detail::ClearOwned();
        return;
    }
    if (detail::IsHost()) {
        DrainIntents();
        SendHostDraws(s);
    } else {
        detail::RefreshOwned();
        SendIntents(s);
        SendWantIfDue(s);
        ApplyInbound();
    }
}

Stats StatsNow() {
    Stats st;
    st.hostSeq = detail::g_hostSeq;
    st.lastSeq = g_lastSeq;
    st.sent = g_sent;
    st.devDropped = g_devDropped;
    st.applied = g_applied;
    st.echoSkipped = g_echoSkipped;
    st.reordered = g_reordered;
    st.cancelled = detail::g_cancelled;
    st.dirtifyRefused = detail::g_dirtifyRefused;
    st.hostLost = detail::g_hostLost;
    st.unreadOpac = detail::g_unreadOpac;
    st.wrongKey = g_wrongKey;
    st.intentsRefused = g_intentsRefused;
    st.pictures = g_pictures;
    st.gaps = g_gaps;
    st.wantsSent = g_wantsSent;
    st.wantsSuppressed = g_wantsSuppressed;
    st.heldDraws = g_heldDraws;
    st.pictureRegressions = g_pictureRegressions;
    st.regressedFrom = g_regressedFrom;
    st.regressedTo = g_regressedTo;
    return st;
}

void OnDisconnect() {
    if (g_sent || g_applied || g_echoSkipped || detail::g_cancelled || detail::g_hostSeq)
        UE_LOGI("window_draw_stream: session end -- hostSeq=%u lastSeq=%u sent=%llu applied=%llu echoSkipped=%llu reordered=%llu "
                "cancelled=%llu dirtifyRefused=%llu hostLost=%llu unreadOpac=%llu wrongKey=%llu sendFailed=%llu",
                detail::g_hostSeq, g_lastSeq, static_cast<unsigned long long>(g_sent), static_cast<unsigned long long>(g_applied),
                static_cast<unsigned long long>(g_echoSkipped), static_cast<unsigned long long>(g_reordered),
                static_cast<unsigned long long>(detail::g_cancelled), static_cast<unsigned long long>(detail::g_dirtifyRefused),
                static_cast<unsigned long long>(detail::g_hostLost), static_cast<unsigned long long>(detail::g_unreadOpac),
                static_cast<unsigned long long>(g_wrongKey), static_cast<unsigned long long>(g_sendFailed));
    ClearQueues();
    detail::ClearOwned();
    detail::g_hostSeq = 0;
    detail::g_nextClientSeq = 1;
    detail::g_foreignApplied = 0;
    detail::g_cancelled = detail::g_dirtifyRefused = detail::g_hostLost = detail::g_unreadOpac = 0;
    g_sent = g_applied = g_echoSkipped = g_reordered = g_wrongKey = g_intentsRefused = g_sendFailed = 0;
    g_lastSeq = 0;
    g_pictureRegressions = 0;
    g_regressedFrom = g_regressedTo = 0;
    g_awaiting = true;
    g_pictures = g_devDropped = g_heldDraws = 0;
    g_expect = 0;
    g_awaitSinceMs = g_lastWantMs = 0;
    g_wantNow = false;
    g_gaps = g_wantsSent = g_wantsSuppressed = g_staleDraws = g_parkedDropped = 0;
    g_dropDone = false;
    WC::ReleaseBrush();
}

}  // namespace coop::window_draw_stream

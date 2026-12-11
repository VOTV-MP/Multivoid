// coop/interactables/window_draw_stream.cpp -- see coop/interactables/window_draw_stream.h. The stream's two ends: the host's numbered draws
// sent from Tick and a client's intents and replay, beside the window singleton the shared scan finds. The hook that reads the draws
// is window_draw_hook.cpp.
//
// Divergences from the precedents, each deliberate. MTA joins a peer with ONE ordered stream, its element snapshot sent before any later
// delta and the deltas withheld on the server (CGame.cpp:1393, CPerPlayerEntity.cpp:199); here the snapshot is a picture on the bulk lane
// that lands seconds after draws on the Default lane, so the stream carries a seq and the CLIENT holds a joiner's draws for its picture
// (the host keeps no per-slot "baseline in flight" bit). Source's predicted entity is dropped when the server's arrives
// (c_baseentity.cpp:2090); a canvas pixel cannot be taken back, so the client keeps its own pixels and skips the host's echo of them.
// MTA relays to everyone but the source (CGame.cpp:2760-2768); a gap-free per-recipient seq cannot skip the author, so the echo comes back.

#include "coop/interactables/window_draw_stream.h"
#include "window_draw_stream_detail.h"

#include "coop/config/config.h"
#include "coop/element/object_scan_hub.h"
#include "coop/element/portable_identity.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/window_canvas.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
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
uint64_t                g_cancelled = 0, g_dirtifyRefused = 0, g_hostLost = 0, g_unreadOpac = 0, g_ownRefused = 0;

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

// The client's inbound draws wait here for the window to be present and no signal to play. A dab is a few hundred bytes of work, so the
// bound is minutes of wiping and never reached in play.
constexpr size_t kMaxQueued = 1024;
// The host's queue of ONE slot's intents, and that slot's budget: an honest wipe is about four dabs a second, so eight a second with a burst
// of sixteen never refuses one, and a flood is refused at the door at no cost to the host.
constexpr size_t kMaxQueuedPerSlot = 128;
constexpr coop::net::IntentBudget kIntentBudget{16.f, 8.f};
// How near a client's player must be to the window for its dab to be drawn: the reach the object-content kinds judge a board or a
// paper by (their kReachCm, 800 cm), here to the closest point of the window's bounds and not to its origin (WithinReach).
constexpr float kReachCm = 800.f;
// Draws replayed per tick. A peer wiping flat out produces four a second, a full session of sixteen sixty-four;
// eight a tick is several hundred a second, so a backlog drains in well under a second and no frame
// pays for more than eight canvas draws.
constexpr int kDrainPerTick = 8;
// A draw that cannot be drawn (something it needs did not resolve) is tried this many ticks, then dropped and said.
constexpr int kMaxDrawTries = 30;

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

// HOST: one queue and one budget per sender slot, drained in turn, so one slot's flood evicts nobody else's dabs.
struct SlotIntents {
    std::deque<N::WindowStrokePayload> q;
    coop::net::IntentBucket            rate;
};
SlotIntents g_slotIntents[N::kMaxPeers];
int g_nextIntentSlot = 1;
std::deque<N::WindowDrawPayload> g_inbound;   // CLIENT
int g_inboundFails = 0;                       // CLIENT: consecutive ticks the head of g_inbound could not be drawn

uint64_t g_sent = 0, g_applied = 0, g_echoSkipped = 0, g_reordered = 0, g_wrongKey = 0, g_intentsRefused = 0, g_sendFailed = 0;
uint64_t g_pictures = 0, g_devDropped = 0, g_heldDraws = 0, g_drawsDropped = 0;
uint32_t g_lastSeq = 0;
// CLIENT: pictures that landed below a draw already drawn, and the first one's two positions.
uint64_t g_pictureRegressions = 0;
uint32_t g_regressedFrom = 0, g_regressedTo = 0;
// CLIENT: the picture is awaited -- a joiner from its start, a peer that saw a gap or overflowed its queue -- and every draw of the stream
// parks until it has landed. g_expect is the seq the stream must carry next.
bool g_awaiting = true;
uint32_t g_expect = 0;
uint64_t g_awaitSinceMs = 0, g_lastWantMs = 0;   // g_awaitSinceMs: when the wait began, 0 before the joiner's world-ready or a gap
bool g_wantNow = false;   // a gap or an overflow: ask as soon as the pacing allows
uint64_t g_gaps = 0, g_wantsSent = 0, g_wantsSuppressed = 0, g_staleDraws = 0, g_parkedDropped = 0;
// The least gap between two asks, and how long a joiner waits for the picture the host pushes before it asks (the backstop). The host
// refuses an ask inside 4000 ms of the last (window_grime.cpp), so an ask a frame early or late at 5000 is never refused.
constexpr uint64_t kWantGapMs = 5000;
constexpr uint64_t kWantAfterMs = 15000;

bool Newer(uint32_t a, uint32_t b) { return static_cast<int32_t>(a - b) > 0; }

// ---- the window singleton, found by the shared scan ----
void*    g_window = nullptr;
int32_t  g_windowIdx = -1;
uint32_t g_windowGen = 0;
uint64_t g_windowKey = 0;
uint64_t g_keyTriedMs = 0;   // the last time an empty identity was read: one read a second until the window has one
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
        g_keyTriedMs = 0;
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

// The window's key: the hash of its portable identity, the same on every peer of one world. Cached for the window's life; a window whose
// identity is not there yet is read once a second, not on every packet.
uint64_t KeyOfWindow() {
    if (g_windowKey != 0) return g_windowKey;
    void* const w = ResolveWindow();
    if (!w) return 0;
    const uint64_t now = coop::net::NowMs();
    if (g_keyTriedMs != 0 && now - g_keyTriedMs < 1000) return 0;
    g_keyTriedMs = now;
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
        if (g_sent <= 3 || g_sent % 200 == 0)
            UE_LOGI("window_draw_stream: sent seq %u brush %u at (%.1f,%.1f) %.0fx%.0f rot=%.1f opac=%.2f from slot %u",
                    p.seq, static_cast<unsigned>(p.brush), p.x, p.y, p.w, p.h, p.rot, p.opac, static_cast<unsigned>(p.originSlot));
    }
    detail::g_hostOut.clear();
}

size_t QueuedIntents() {
    size_t n = 0;
    for (const SlotIntents& si : g_slotIntents) n += si.q.size();
    return n;
}

int NextIntentSlot(int slot) { return slot + 1 >= N::kMaxPeers ? 1 : slot + 1; }

// A client's dab is drawn on the host's window through its own canvas session; the hook numbers the draw and the Tick sends it. One dab
// per slot in turn, so a slot that queued many starves nobody.
void DrainIntents() {
    static bool s_saidHeld = false, s_saidUnnumbered = false;
    static int s_headFails = 0;
    const size_t queued = QueuedIntents();
    if (queued == 0) return;
    void* const win = ResolveWindow();
    const bool signalPlaying = win && WC::IsSignalPlaying();
    if (!win || signalPlaying) {
        // Held, not dropped: the dabs wait in the queue for the window or for the signal to end. Said once per hold.
        if (!s_saidHeld) {
            s_saidHeld = true;
            UE_LOGI("window_draw_stream: HOST holds %zu client dab(s): %s", queued,
                    win ? "a signal is playing, the game's own draw refuses" : "the window is not resolved");
        }
        return;
    }
    s_saidHeld = false;
    int drawn = 0, empty = 0;
    while (drawn < kDrainPerTick && empty < N::kMaxPeers - 1) {
        const int slot = g_nextIntentSlot;
        std::deque<N::WindowStrokePayload>& q = g_slotIntents[slot].q;
        if (q.empty()) {
            g_nextIntentSlot = NextIntentSlot(slot);
            ++empty;
            continue;
        }
        empty = 0;
        const N::WindowStrokePayload in = q.front();
        WC::Dab dab;
        dab.x = in.x;
        dab.y = in.y;
        dab.w = dab.h = in.size;
        dab.opac = in.opac;
        dab.col = in.col;
        detail::g_replayOrigin = static_cast<uint8_t>(slot);
        detail::g_replayClientSeq = in.clientSeq;
        const uint32_t numberedBefore = detail::g_hostSeq;
        bool ok;
        {
            detail::ApplyScope scope;
            ok = WC::DrawDab(win, dab);
        }
        detail::g_replayOrigin = 0;
        detail::g_replayClientSeq = 0;
        if (ok && detail::g_hostSeq == numberedBefore && !s_saidUnnumbered) {
            // The draw ran and the pre hook numbered nothing, so no client would ever get it: said once.
            s_saidUnnumbered = true;
            UE_LOGW("window_draw_stream: HOST replayed slot %d's dab #%u and the draw hook numbered no draw -- it is not streamed", slot,
                    static_cast<unsigned>(in.clientSeq));
        }
        if (!ok) {
            // One attempt per tick, not one per queued dab: a draw fails because something it needs did not resolve, and that answer
            // will not differ for the dab behind it in the same frame. A dab that fails kMaxDrawTries ticks running is dropped.
            if (++s_headFails < kMaxDrawTries) {
                if (s_headFails == 1)
                    UE_LOGW("window_draw_stream: HOST replay of slot %d's dab failed at (%.1f,%.1f) -- tried again for %d ticks", slot,
                            dab.x, dab.y, kMaxDrawTries);
                return;
            }
            UE_LOGW("window_draw_stream: HOST dropped slot %d's dab #%u after %d failed ticks: that client's canvas holds a dab the host's "
                    "does not", slot, static_cast<unsigned>(in.clientSeq), kMaxDrawTries);
            s_headFails = 0;
            q.pop_front();
            ++g_drawsDropped;
            return;
        }
        s_headFails = 0;
        q.pop_front();
        g_nextIntentSlot = NextIntentSlot(slot);
        ++g_applied;
        ++drawn;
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
        if (g_sent <= 3 || g_sent % 200 == 0)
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
    // A joiner is pushed its picture at its world-ready edge; it asks only when that never came, counted from that edge (or from the
    // gap that began the wait), never from a tick before its world was up.
    const bool stuck = g_awaitSinceMs != 0 && now - g_awaitSinceMs >= kWantAfterMs && (g_lastWantMs == 0 || now - g_lastWantMs >= kWantAfterMs);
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
    if (g_wantNow) UE_LOGI("window_draw_stream: asked the host for the window's picture (#%llu)", static_cast<unsigned long long>(g_wantsSent));
    else UE_LOGW("window_draw_stream: the host's picture did not come within %llu ms: asked for it (#%llu, the backstop)",
                 static_cast<unsigned long long>(kWantAfterMs), static_cast<unsigned long long>(g_wantsSent));
    g_wantNow = false;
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
        if (TakeOwnEcho(e)) {
            g_inbound.pop_front();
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
        bool ok;
        {
            detail::ApplyScope scope;
            ok = WC::DrawDab(win, dab);
        }
        if (!ok) {
            // The draw stays at the head and is tried next tick; kMaxDrawTries ticks running and it is dropped, which is a gap in the
            // stream like any other: the window asks for the host's picture, which holds the draw.
            if (++g_inboundFails < kMaxDrawTries) {
                if (g_inboundFails == 1)
                    UE_LOGW("window_draw_stream: replay of seq %u failed at (%.1f,%.1f) -- tried again for %d ticks", e.seq, dab.x, dab.y,
                            kMaxDrawTries);
                return;
            }
            UE_LOGW("window_draw_stream: replay of seq %u dropped after %d failed ticks", e.seq, kMaxDrawTries);
            g_inboundFails = 0;
            g_inbound.pop_front();
            ++g_drawsDropped;
            ++g_gaps;
            BeginAwait("a draw could not be drawn");
            return;
        }
        g_inboundFails = 0;
        g_inbound.pop_front();
        ++detail::g_foreignApplied;
        g_lastSeq = e.seq;
        ++g_applied;
        if (g_applied <= 3 || g_applied % 200 == 0)
            UE_LOGI("window_draw_stream: applied seq %u brush %u at (%.1f,%.1f) %.0fx%.0f rot=%.1f opac=%.2f", e.seq,
                    static_cast<unsigned>(e.brush), dab.x, dab.y, dab.w, dab.h, dab.rot, dab.opac);
    }
}

void ClearQueues() {
    detail::g_hostOut.clear();
    detail::g_intentOut.clear();
    detail::g_predicted.clear();
    for (SlotIntents& si : g_slotIntents) si.q.clear();
    g_inbound.clear();
}

// The stream starts over: a session ended, or the world changed and the window with it. The host's own numbering (g_hostSeq) is not
// touched here: the clients' expectation of it is.
void ResetStream() {
    ClearQueues();
    g_inboundFails = 0;
    g_lastSeq = 0;
    g_awaiting = true;
    g_expect = 0;
    g_awaitSinceMs = g_lastWantMs = 0;   // the wait begins at this peer's next world-ready edge (OnClientWorldReady)
    g_wantNow = false;
    g_windowKey = 0;
    g_keyTriedMs = 0;
}

// A world change is announced by the engine's world edge: the window is another one, its stream is not this one's.
void OnWorldChange() noexcept { ResetStream(); }

}  // namespace

void Install(coop::net::Session* session) {
    detail::g_session.store(session, std::memory_order_release);
    RegisterWithScanHub();
    ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
}

void OnClientWorldReady() {
    // The picture is pushed at the host's receipt of this announce: the wait the backstop counts begins here.
    if (g_awaiting && g_awaitSinceMs == 0) g_awaitSinceMs = coop::net::NowMs();
}

void OnPeerLeft(int slot) {
    if (slot < 1 || slot >= N::kMaxPeers) return;
    g_slotIntents[slot] = SlotIntents{};   // the next occupant's budget and queue are its own
    for (detail::HostDraw& h : detail::g_hostOut)
        if (h.d.origin == slot) h.d.origin = 0, h.d.clientSeq = 0;   // a draw it left unsent is no one's echo to skip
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

// What the reach check read, for the line that says a refusal.
struct ReachRead {
    bool bodyRead = false, boundsRead = false;
    ue_wrap::FVector body{}, origin{}, centre{}, extent{};
    float distCm = 0.f;
};

static bool IsZero(const ue_wrap::FVector& v) { return v.X == 0.f && v.Y == 0.f && v.Z == 0.f; }

// The host's own view of the sender (the pose stream's place of its puppet) against the window's BOUNDS: the window is a large actor whose
// origin is not its glass, so the distance is to the closest point of its box (the colliding components', else every component's: a zero
// extent is no bounds, engine::ActorReachSphere). A box that cannot be read measures to the origin, as a point. A place the host has none
// of is out of reach.
static bool WithinReach(uint8_t slot, void* window, ReachRead& r) {
    namespace E = ue_wrap::engine;
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    r = ReachRead{};
    if (!rp || !rp->valid() || !rp->TryGetStreamedLocation(r.body) || !E::TryGetActorLocation(window, r.origin)) return false;
    r.bodyRead = true;
    r.boundsRead = (E::GetActorBounds(window, true, r.centre, r.extent) && !IsZero(r.extent)) ||
                   (E::GetActorBounds(window, false, r.centre, r.extent) && !IsZero(r.extent));
    if (!r.boundsRead) r.centre = r.origin, r.extent = ue_wrap::FVector{};
    const auto out = [](float d, float half) { return std::max(std::fabs(d) - half, 0.f); };
    const float dx = out(r.body.X - r.centre.X, r.extent.X), dy = out(r.body.Y - r.centre.Y, r.extent.Y),
                dz = out(r.body.Z - r.centre.Z, r.extent.Z);
    r.distCm = std::sqrt(dx * dx + dy * dy + dz * dz);
    return r.distCm <= kReachCm;
}

void OnIntent(const coop::net::WindowStrokePayload& payload, uint8_t senderPeerSlot) {
    static bool s_saidRefused = false, s_saidFirst = false, s_saidRate = false, s_saidReach = false, s_saidFull = false;
    if (!detail::IsHost() || senderPeerSlot == 0 || senderPeerSlot >= N::kMaxPeers) {
        if (!s_saidRefused) {
            s_saidRefused = true;
            UE_LOGW("window_draw_stream: a client dab #%u from slot %u is refused: %s", static_cast<unsigned>(payload.clientSeq),
                    static_cast<unsigned>(senderPeerSlot), detail::IsHost() ? "the sender is no seated client" : "this peer is not the host");
        }
        return;
    }
    SlotIntents& si = g_slotIntents[senderPeerSlot];
    // Refused here, at no cost to the host: past the slot's budget, out of the window's reach, or past the slot's queue.
    const char* why = nullptr;
    bool* said = nullptr;
    char reachWhy[360];
    ReachRead rr;
    if (!si.rate.Take(kIntentBudget, coop::net::NowMs())) {
        why = "past its dab rate";
        said = &s_saidRate;
    } else if (void* const win = ResolveWindow(); !win || !WithinReach(senderPeerSlot, win, rr)) {
        said = &s_saidReach;
        if (!win) why = "the window is not resolved";
        else if (!rr.bodyRead) why = "the host has no place for its player (no pose, or the window's origin did not read)";
        else {
            std::snprintf(reachWhy, sizeof(reachWhy),
                          "its player at (%.0f,%.0f,%.0f) is %.0f cm from the window's %s (reach %.0f cm); origin (%.0f,%.0f,%.0f), "
                          "box centre (%.0f,%.0f,%.0f) half-extent (%.0f,%.0f,%.0f)",
                          rr.body.X, rr.body.Y, rr.body.Z, rr.distCm, rr.boundsRead ? "bounds" : "origin (bounds unread)", kReachCm,
                          rr.origin.X, rr.origin.Y, rr.origin.Z, rr.centre.X, rr.centre.Y, rr.centre.Z, rr.extent.X, rr.extent.Y,
                          rr.extent.Z);
            why = reachWhy;
        }
    } else if (si.q.size() >= kMaxQueuedPerSlot) {
        why = "its queue is full";
        said = &s_saidFull;
    }
    if (why) {
        ++g_intentsRefused;
        if (!*said) {
            *said = true;
            UE_LOGW("window_draw_stream: HOST refuses slot %u's dab #%u: %s (said once per cause; counted in intentsRefused)",
                    static_cast<unsigned>(senderPeerSlot), static_cast<unsigned>(payload.clientSeq), why);
        }
        return;
    }
    si.q.push_back(payload);
    if (!s_saidFirst) {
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
    if (detail::IsHost()) return detail::g_hostOut.empty() && QueuedIntents() == 0;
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
        return;
    }
    if (detail::IsHost()) {
        DrainIntents();
        SendHostDraws(s);
    } else {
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
    if (g_intentsRefused || g_drawsDropped || detail::g_ownRefused)
        UE_LOGI("window_draw_stream: session end -- intentsRefused=%llu drawsDropped=%llu ownRefused=%llu",
                static_cast<unsigned long long>(g_intentsRefused), static_cast<unsigned long long>(g_drawsDropped),
                static_cast<unsigned long long>(detail::g_ownRefused));
    ResetStream();
    for (SlotIntents& si : g_slotIntents) si = SlotIntents{};
    g_nextIntentSlot = 1;
    detail::g_hostSeq = 0;
    detail::g_nextClientSeq = 1;
    detail::g_foreignApplied = 0;
    detail::g_cancelled = detail::g_dirtifyRefused = detail::g_hostLost = detail::g_unreadOpac = detail::g_ownRefused = 0;
    g_sent = g_applied = g_echoSkipped = g_reordered = g_wrongKey = g_intentsRefused = g_sendFailed = g_drawsDropped = 0;
    g_pictureRegressions = 0;
    g_regressedFrom = g_regressedTo = 0;
    g_pictures = g_devDropped = g_heldDraws = 0;
    g_gaps = g_wantsSent = g_wantsSuppressed = g_staleDraws = g_parkedDropped = 0;
    g_dropDone = false;
    WC::ReleaseBrush();
}

}  // namespace coop::window_draw_stream

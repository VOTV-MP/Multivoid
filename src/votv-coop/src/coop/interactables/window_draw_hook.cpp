// coop/interactables/window_draw_hook.cpp -- the bay window's draw hook (see coop/interactables/window_draw_stream.h): a pre hook on
// UCanvas::K2_DrawMaterial, gated first by a class-pointer compare of the calling frame against d_window_C, and the client's refusal of
// the window's own dirt timer.
//
// HOST: every draw the window makes -- the splotch `dirty` rolls, a sponge's dab held or thrown, the replay of a client's dab (named by
// the replay's scope, since it reaches the canvas with no Blueprint frame) -- is numbered here and appended to the stream; only a pre hook can read the draw's own place, size and rotation, and the brush's scalars
// are read out of its parameter array with plain loads (a call into the engine from inside a hook is not allowed).
// CLIENT: a draw of a sponge this client's physics owns stays and goes to the host as an intent; every other draw on the window is
// cancelled, since the host's stream carries it (the dirt timer's, a sponge another peer owns).
//
// The K2_DrawMaterial callers of the game are few (the window, the radar's path wipes), so the forwarder's parameter stepping on
// every armed call is paid rarely; the hook is armed only while a session runs.

#include "window_draw_hook.h"

#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_syncer.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/devices/window_canvas.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <atomic>
#include <cstring>

namespace coop::window_draw_hook {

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

void SetSession(coop::net::Session* session) { g_session.store(session, std::memory_order_release); }
coop::net::Session* GetSession() { return g_session.load(std::memory_order_acquire); }

bool IsHost() {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == coop::net::Role::Host;
}
bool IsClient() {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == coop::net::Role::Client;
}

void ResetSession() {
    g_hostSeq = 0;
    g_nextClientSeq = 1;
    g_foreignApplied = 0;
    g_cancelled = g_dirtifyRefused = g_hostLost = g_unreadOpac = g_ownRefused = 0;
}

namespace {

namespace R  = ue_wrap::reflection;
namespace WC = ue_wrap::window_canvas;
namespace UH = ue_wrap::ufunction_hook;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowDrawMaterial, "window_draw_stream", L"Canvas", L"K2_DrawMaterial", Declared);
UE_FACT_FN(kRowDirtify, "window_draw_stream", L"d_window_C", L"dirtify", Declared);
constexpr int kTagDirtify = 0x57444901;   // 'WDI'

// The most draws the host holds between two ticks; past it a draw is still numbered (the clients see the gap) and counted lost.
constexpr size_t kMaxHostOut = 1024;
constexpr size_t kMaxIntentOut = 256;
constexpr size_t kMaxPredicted = 256;

bool g_installed = false;
bool g_hookArmed = false;
ue_wrap::facts::Resolved g_drawHook;
bool g_dirtifyTried = false;

// CLIENT, at a draw: whether the draw's material is the brush of a sponge or mop this client's physics owns. The hook cannot see which
// sponge drew (the frame it is given is the window's: cleanPhys calls the canvas, and the sponge is that function's argument), so the
// brush is matched to its sponge, which is the draw's own identity: every sponge makes its own dynmat. Plain loads only.
struct OwnerQuery {
    void* material;
    void* me;
    bool  owns;
};

void VisitSponge(void* ctx, void* sponge) {
    OwnerQuery& q = *static_cast<OwnerQuery*>(ctx);
    if (q.owns || WC::SpongeBrush(sponge) != q.material) return;
    // Held in the hand or by the physics grab, or thrown and simulated here (the syncer's table holds it): this client's physics is
    // the sponge's, so its dab is this client's to draw.
    q.owns = WC::HoldsActor(q.me, sponge) || ue_wrap::engine::IsMainPlayerGrabbing(q.me, sponge) ||
             coop::prop_syncer::AuthorsActorHere(sponge);
}

bool OwnsBrush(void* material) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return false;
    OwnerQuery q{material, me, false};
    for (const wchar_t* cls : {L"prop_sponge_C", L"prop_mop_C"}) {
        ue_wrap::world_instances::ForEach(cls, &VisitSponge, &q);
        if (q.owns) return true;
    }
    return false;
}

// HOST: the draw is the window's, numbered and kept for the Tick.
void RecordHost(const WC::DrawCall& c) {
    const uint32_t seq = ++g_hostSeq;
    if (g_hostOut.size() >= kMaxHostOut) {
        ++g_hostLost;
        return;
    }
    HostDraw h;
    h.seq = seq;
    h.d.origin = g_applyDepth > 0 ? g_replayOrigin : 0;
    h.d.clientSeq = g_applyDepth > 0 ? g_replayClientSeq : 0;
    h.d.brush = WC::IsDynamicBrush(c.material) ? 1 : 0;
    if (!WC::ReadBrushScalars(c.material, h.d.opac, h.d.col)) ++g_unreadOpac;
    h.d.x = c.x;
    h.d.y = c.y;
    h.d.w = c.w;
    h.d.h = c.h;
    h.d.rot = c.rot;
    g_hostOut.push_back(h);
}

// CLIENT: a dab of this client's own sponge goes to the host, and stays on its canvas while the tables have room for its echo. True
// when it stays. A full prediction table cancels the local draw but still sends the intent, so the host's echo draws it (the dab
// is seen late, never on one canvas alone); a full intent queue cancels it and sends nothing. Each is said once.
bool PredictOwn(const WC::DrawCall& c) {
    static bool s_saidPredicted = false, s_saidIntents = false;
    if (g_intentOut.size() >= kMaxIntentOut) {
        ++g_ownRefused;
        if (!s_saidIntents) {
            s_saidIntents = true;
            UE_LOGW("window_draw_stream: %zu dabs wait to be sent: this one is cancelled and not sent", kMaxIntentOut);
        }
        return false;
    }
    Intent in;
    in.clientSeq = g_nextClientSeq++;
    if (g_nextClientSeq == 0) g_nextClientSeq = 1;   // 0 names no dab
    in.x = c.x;
    in.y = c.y;
    in.size = c.w;
    WC::ReadBrushScalars(c.material, in.opac, in.col);
    g_intentOut.push_back(in);
    if (g_predicted.size() >= kMaxPredicted) {
        ++g_ownRefused;
        if (!s_saidPredicted) {
            s_saidPredicted = true;
            UE_LOGW("window_draw_stream: %zu own dabs are waiting for their echo: this one is cancelled here and drawn by the host's echo",
                    kMaxPredicted);
        }
        return false;
    }
    g_predicted.push_back(Prediction{in.clientSeq, g_foreignApplied});
    return true;
}

sg::Verdict OnDrawPre(void* /*canvas*/, void* sourceObject, const uint8_t* parms) {
    // A draw of the window's own Blueprint has the window as its calling frame. Our replay (DrawDab) calls the canvas straight through
    // ProcessEvent, whose frame is the canvas's own, so a replay in progress is named by its scope and not by the frame.
    if (g_applyDepth == 0 && !WC::IsWindowFrame(sourceObject)) return sg::Verdict::Run;   // the game's other callers: untouched
    WC::DrawCall c;
    if (!WC::ReadDrawCall(parms, c)) return sg::Verdict::Run;
    if (IsHost()) {
        RecordHost(c);
        return sg::Verdict::Run;
    }
    if (g_applyDepth > 0) return sg::Verdict::Run;   // this client's own replay of the host's draw
    if (WC::IsDynamicBrush(c.material) && OwnsBrush(c.material)) {
        if (PredictOwn(c)) return sg::Verdict::Run;
        return sg::Verdict::Cancel;   // counted in g_ownRefused, not as a draw the stream carries
    }
    ++g_cancelled;
    return sg::Verdict::Cancel;
}

// CLIENT: the timer's splotch is the host's to draw, and the host's stream brings it.
sg::Verdict OnDirtifyPre(const sg::Call&) {
    if (!IsClient()) return sg::Verdict::Run;
    ++g_dirtifyRefused;
    return sg::Verdict::Cancel;
}

}  // namespace

bool EnsureHook(bool armed) {
    if (g_installed) return true;
    if (!WC::EnsureDrawRead()) return false;
    g_drawHook = ue_wrap::facts::Resolve(kRowDrawMaterial);
    if (!UH::InstallPreHook(g_drawHook, &OnDrawPre, armed)) return false;
    g_installed = true;
    g_hookArmed = armed;
    g_hostOut.reserve(kMaxHostOut);
    g_intentOut.reserve(kMaxIntentOut);
    g_predicted.reserve(kMaxPredicted);
    UE_LOGI("window_draw_stream: K2_DrawMaterial pre-hook installed");
    return true;
}

void ArmHook(bool armed) {
    if (!g_installed || g_hookArmed == armed) return;
    UH::SetArmed(g_drawHook.Fn(), &OnDrawPre, armed);
    g_hookArmed = armed;
}

void EnsureDirtifyWatch() {
    if (g_dirtifyTried) return;
    g_dirtifyTried = true;
    // A refusal is final for this game build: one attempt, the outcome said once.
    if (sg::WatchName(kRowDirtify, kTagDirtify, &OnDirtifyPre, nullptr))
        UE_LOGI("window_draw_hook: the watch on the window's dirtify is registered");
    else
        UE_LOGE("window_draw_hook: the watch on the window's dirtify was refused -- a client's window dirties on its own");
}

}  // namespace coop::window_draw_hook

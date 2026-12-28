// coop/world/lake_glow_sync.cpp -- see coop/world/lake_glow_sync.h.

#include "coop/world/lake_glow_sync.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"

#include "ue_wrap/actors/lake_glow.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>

namespace coop::lake_glow_sync {
namespace {

namespace N  = coop::net;
namespace LG = ue_wrap::lake_glow;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowSetActive, "lake_glow_sync", L"lakeglow_C", L"SetActive", Declared);
constexpr int kTag = 0x4C474C57;   // 'LGLW'

std::atomic<N::Session*> g_session{nullptr};
bool g_watchTried = false;

N::Session* Hosting() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == N::Role::Host ? s : nullptr;
}

// To every client (`slot` -1) or to one.
void Send(N::Session& s, bool on, int slot) {
    N::EventCuePayload p{};
    p.cueId = kCueLakeGlow;
    p.x = on ? 1.f : 0.f;
    if (slot < 0) s.SendReliable(N::ReliableKind::EventCue, &p, sizeof(p));
    else s.SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p));
}

// HOST: the glow's one writer of `isActive` ran.
void OnSetActivePost(const sg::Call& call) {
    if (call.tag != kTag) return;
    N::Session* const s = Hosting();
    bool on = false;
    if (!s || !s->connected() || call.object != LG::Current() || !LG::ReadActive(call.object, on)) return;
    Send(*s, on, -1);
    UE_LOGI("lake_glow: the host's glow turned %s -- sent", on ? "on" : "off");
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchTried) return;
    g_watchTried = true;
    // A refusal is final for this game build: one attempt, the outcome said once.
    if (!sg::WatchName(kRowSetActive, kTag, nullptr, &OnSetActivePost))
        UE_LOGE("lake_glow: the watch on lakeglow_C::SetActive was refused -- a change reaches joiners alone");
}

void SendJoin(int slot) {
    N::Session* const s = Hosting();
    bool on = false;
    if (!s || !LG::ReadActive(LG::Current(), on)) return;
    Send(*s, on, slot);
    UE_LOGI("lake_glow: slot %d's world is ready -- the glow (%s) sent to it", slot, on ? "on" : "off");
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueLakeGlow) return false;
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || s->role() != N::Role::Client || (p.x != 0.f && p.x != 1.f)) return true;
    const bool want = p.x == 1.f;
    void* const glow = LG::Current();
    bool on = false;
    if (!LG::ReadActive(glow, on)) {
        UE_LOGW("lake_glow: the host's glow is %s and this world holds none", want ? "on" : "off");
        return true;
    }
    if (on != want)   // a call that changes nothing would start its loop and splash again
        UE_LOGI("lake_glow: the host's glow is %s -- this one's SetActive ran=%d", want ? "on" : "off",
                LG::SetActive(glow, want) ? 1 : 0);
    return true;
}

void OnDisconnect() { g_session.store(nullptr, std::memory_order_release); }

}  // namespace coop::lake_glow_sync

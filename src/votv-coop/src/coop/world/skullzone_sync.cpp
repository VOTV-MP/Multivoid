// coop/world/skullzone_sync.cpp -- see coop/world/skullzone_sync.h.

#include "coop/world/skullzone_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // skullzone_off, skullzone_join_off: the skull ritual drill's reds
#include "coop/net/protocol.h"
#include "coop/net/session.h"

#include "ue_wrap/actors/skullzone.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>

namespace coop::skullzone_sync {
namespace {

namespace N  = coop::net;
namespace sg = ue_wrap::script_gate;
namespace SZ = ue_wrap::skullzone;

UE_FACT_FN(kRowTick, "skullzone_sync", L"skullzone_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowActivate, "skullzone_sync", L"skullzone_C", L"Activate", Declared);
UE_FACT_FN(kRowBhole, "skullzone_sync", L"skullzone_C", L"bhole", Declared);
constexpr int kTagTick = 0x534B5A30;      // 'SKZ0'
constexpr int kTagActivate = 0x534B5A31;  // 'SKZ1'
constexpr int kTagBhole = 0x534B5A32;     // 'SKZ2'
constexpr uint64_t kWaitMs = 20000;       // a cue owed while the zone is not here, kept this long

std::atomic<N::Session*> g_session{nullptr};
bool g_watchedTried = false;
bool g_applying = false;   // CLIENT: the zone's own Activate or bhole runs for the host's cue
uint8_t g_hostState = 0;   // HOST: the edge last sent this session: 0 none, 1 active, 2 the portal open
uint8_t g_hereState = 0;   // CLIENT: what the host's cues have run on this zone
uint8_t g_owed = 0;        // CLIENT: the state a cue named while the zone was not here
uint64_t g_owedUntil = 0;
uint32_t g_sent = 0, g_ran = 0, g_refused = 0;

N::Session* Running() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() ? s : nullptr;
}
bool IsClient() { N::Session* s = Running(); return s && s->role() == N::Role::Client; }

void Send(N::Session& s, uint8_t state, int slot) {
    void* const zone = SZ::Find();
    ue_wrap::FVector at{};
    if (!zone || !ue_wrap::engine::TryGetActorLocation(zone, at)) return;
    for (uint8_t st = slot < 0 ? state : 1; st <= state; ++st) {   // a joiner takes the activation before the portal
        N::EventCuePayload p{};
        p.cueId = st == 2 ? kCueSkullzonePortal : kCueSkullzoneActive;
        p.x = at.X;
        p.y = at.Y;
        p.z = at.Z;
        const bool ok = slot < 0 ? s.SendReliable(N::ReliableKind::EventCue, &p, sizeof(p))
                                 : s.SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p));
        if (ok) ++g_sent;
    }
}

// CLIENT: the zone here decides nothing; the host's cues run it.
sg::Verdict OnClientPre(const sg::Call&) {
    if (!IsClient() || g_applying) return sg::Verdict::Run;
    if (++g_refused == 1) UE_LOGI("skullzone_sync: this client's own skull ritual refused -- the host's zone decides");
    return sg::Verdict::Cancel;
}

void OnHostPost(const sg::Call& c) {
    N::Session* const s = Running();
    if (!s || s->role() != N::Role::Host) return;
    const uint8_t state = c.tag == kTagBhole ? 2 : 1;
    if (state <= g_hostState) return;
    g_hostState = state;
    if (!s->connected()) return;   // a joiner takes it from SendJoin
    Send(*s, state, -1);
    UE_LOGI("skullzone_sync: the host's %s -- sent to every client", state == 2 ? "portal opened" : "ritual activated");
}

// CLIENT: the zone's own edges up to `state`, each once. False while the zone is not here.
bool RunHere(uint8_t state) {
    void* const zone = SZ::Find();
    if (!zone) return false;
    g_applying = true;
    if (state >= 1 && g_hereState < 1 && !SZ::IsActive(zone)) SZ::CallActivate(zone);
    if (state >= 2 && g_hereState < 2) SZ::CallBhole(zone);
    g_applying = false;
    if (state > g_hereState) {
        g_hereState = state;
        ++g_ran;
        UE_LOGI("skullzone_sync: the host's %s here", state == 2 ? "portal opened" : "ritual activated");
    }
    return true;
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchedTried) return;
    g_watchedTried = true;
    // [dev] skullzone_off, the skull ritual drill's red: no watch, so every copy decides its own ritual as before.
    if (coop::config::ResolveFlag(coop::config_registry::rows::skullzone_off)) {
        UE_LOGI("skullzone_sync: off (skullzone_off) -- every copy decides its own ritual");
        return;
    }
    // A refusal is final for this game build: one attempt, the outcome said once.
    if (!sg::WatchName(kRowTick, kTagTick, &OnClientPre, nullptr) ||
        !sg::WatchName(kRowActivate, kTagActivate, &OnClientPre, &OnHostPost) ||
        !sg::WatchName(kRowBhole, kTagBhole, &OnClientPre, &OnHostPost))
        UE_LOGE("skullzone_sync: a watch on skullzone_C was refused -- the skull ritual stays each copy's own");
}

void Tick() {
    if (!g_owed || !IsClient()) return;
    if (RunHere(g_owed) || ::GetTickCount64() > g_owedUntil) g_owed = 0;
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueSkullzoneActive && p.cueId != kCueSkullzonePortal) return false;
    if (!IsClient() || !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return true;
    const uint8_t state = p.cueId == kCueSkullzonePortal ? 2 : 1;
    if (!RunHere(state) && state > g_owed) {
        g_owed = state;
        g_owedUntil = ::GetTickCount64() + kWaitMs;
    }
    return true;
}

void SendJoin(int slot) {
    N::Session* const s = Running();
    if (!s || s->role() != N::Role::Host || slot < 1 || slot >= static_cast<int>(N::kMaxPeers)) return;
    // The state is read off the host's zone, not remembered: a world load starts a zone of its own.
    void* const zone = SZ::Find();
    const uint8_t state = !zone ? 0 : SZ::PortalOpen(zone) ? 2 : SZ::IsActive(zone) ? 1 : 0;
    if (!state) return;
    // [dev] skullzone_join_off, the drill's join red: the joiner is sent nothing and its zone stays idle.
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::skullzone_join_off);
    if (off) return;
    Send(*s, state, slot);
    UE_LOGI("skullzone_sync: slot %d's world is ready -- the ritual's state %u sent to it", slot, static_cast<unsigned>(state));
}

void OnDisconnect() {
    if (g_sent || g_ran || g_refused)
        UE_LOGI("skullzone_sync: session end -- cues sent %u, run here %u, own runs refused %u", g_sent, g_ran, g_refused);
    g_sent = g_ran = g_refused = 0;
    g_hostState = g_hereState = g_owed = 0;
    g_applying = false;
}

}  // namespace coop::skullzone_sync

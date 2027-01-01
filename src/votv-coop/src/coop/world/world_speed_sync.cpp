// coop/world/world_speed_sync.cpp -- see coop/world/world_speed_sync.h.

#include "coop/world/world_speed_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/actors/sleep.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <string>

namespace coop::world_speed_sync {
namespace {

namespace N   = coop::net;
namespace SG  = ue_wrap::script_gate;
namespace SLP = ue_wrap::sleep;

// The clock's timeline `a` sets the speed in its update, and rests in its finish.
UE_FACT_FN(kRowUpdate, "world_speed_sync", L"prop_timeclock_C", L"a__UpdateFunc", Declared);
UE_FACT_FN(kRowFinished, "world_speed_sync", L"prop_timeclock_C", L"a__FinishedFunc", Declared);
UE_FACT_FN(kRowWakeup, "world_speed_sync", L"mainGamemode_C", L"wakeup", Declared);
constexpr int   kTagUpdate   = 0x57535031;  // 'WSP1'
constexpr int   kTagFinished = 0x57535032;  // 'WSP2'
constexpr int   kTagWakeup   = 0x57535033;  // 'WSP3'
constexpr float kStep        = 0.02f;       // a speed this far from the last told is told

N::Session* g_session = nullptr;
bool g_installed = false;
float g_clock = 1.f;   // HOST: the speed the clock left the world at (1: the world's own)
float g_host = 1.f;    // CLIENT: the host's speed as last told
uint32_t g_ends = 0;   // the clock timelines ended here

// [dev] The drill's red arms, one leg each.
bool Red(const char* leg) {
    static const std::string red = coop::config::ResolveEnum(::coop::config_registry::rows::world_speed_red);
    return red == leg;
}

void Send(float speed, int toSlot) {
    N::WorldSpeedPayload p{};
    p.speed = speed;
    if (toSlot < 0) g_session->SendReliable(N::ReliableKind::WorldSpeed, &p, sizeof(p));
    else g_session->SendReliableToSlot(toSlot, N::ReliableKind::WorldSpeed, &p, sizeof(p));
}

// HOST: the world's speed now, told when it moved a step, or at all when `last`. Kept with nobody connected too.
void Tell(bool last, const char* why) {
    if (!g_session || !g_session->running() || g_session->role() != N::Role::Host) return;
    const float v = SLP::GetGlobalTimeDilation();
    if (v <= 0.f || v == g_clock || (!last && std::fabs(v - g_clock) < kStep)) return;
    g_clock = v;
    if (g_session->connected()) Send(v, -1);
    if (last) UE_LOGI("[WORLD-SPEED] host: %s at %.3f", why, v);
}

// CLIENT: the world at the host's speed. A clock's turn is some thirty of these, so only a failure is said here.
bool Apply() {
    const bool ok = SLP::SetGlobalTimeDilation(g_host);
    if (!ok) UE_LOGW("[WORLD-SPEED] client: the host's world speed %.3f could not be set", g_host);
    return ok;
}

void OnUpdatePost(const SG::Call&) { Tell(false, "the clock moved"); }
void OnFinishedPost(const SG::Call&) {
    Tell(true, "the clock's timeline ended");
    ++g_ends;
}

// The game's wake has put the world back at 1: a clock's speed is over on a host, and still stands for a client.
void OnWakeupPost(const SG::Call&) {
    if (!g_session || !g_session->running()) return;
    if (g_session->role() == N::Role::Host) {
        if (g_clock != 1.f && !Red("hostwake")) Tell(true, "a wake put the world back");
    } else if (g_session->connected() && g_host != 1.f && !SLP::IsSleeping() && !Red("rest")) {
        if (Apply()) UE_LOGI("[WORLD-SPEED] client: awake, back at the host's world speed %.3f", g_host);
    }
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_installed) return;
    const bool update = SG::WatchName(kRowUpdate, kTagUpdate, nullptr, &OnUpdatePost);
    const bool finished = SG::WatchName(kRowFinished, kTagFinished, nullptr, &OnFinishedPost);
    const bool wake = SG::WatchName(kRowWakeup, kTagWakeup, nullptr, &OnWakeupPost);
    g_installed = true;  // a refusal is final for this build: said once
    if (!update || !finished || !wake)
        UE_LOGW("world_speed_sync: a watch was refused (update %d, finished %d, wakeup %d); a client keeps its own world speed",
                update ? 1 : 0, finished ? 1 : 0, wake ? 1 : 0);
}

void SendJoin(int slot) {
    if (!g_session || !g_session->connected() || g_session->role() != N::Role::Host) return;
    if (slot < 1 || slot >= static_cast<int>(N::kMaxPeers) || g_clock == 1.f || Red("join")) return;
    // A world loaded since runs at its own speed, and a sleeping host's at the sleep's: neither is the clock's.
    if (std::fabs(SLP::GetGlobalTimeDilation() - g_clock) >= kStep) return;
    Send(g_clock, slot);
}

void OnState(float speed) {
    g_host = speed;
    if (Red("apply") || SLP::IsSleeping()) return;  // a rest holds its own; its wake takes the host's
    Apply();
}

void OnDisconnect() { g_host = 1.f; }

uint32_t ClockEnds() { return g_ends; }

}  // namespace coop::world_speed_sync

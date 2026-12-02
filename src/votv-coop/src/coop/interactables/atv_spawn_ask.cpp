// coop/interactables/atv_spawn_ask.cpp -- see coop/interactables/atv_spawn_ask.h.

#include "coop/interactables/atv_spawn_ask.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/world/votv_lib.h"

#include <windows.h>

#include <cmath>
#include <cstdint>

namespace coop::atv_spawn_ask {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;

constexpr float kReachCm = 2000.f;
constexpr uint64_t kAskGapMs = 3000;

N::Session* g_session = nullptr;
uint64_t g_lastAsk[N::kMaxPeers] = {};     // HOST: each slot's last granted ask
bool g_saidRefused[N::kMaxPeers] = {};     // HOST: a slot's first refusal is said, the rest are counted
uint32_t g_asked = 0, g_granted = 0, g_refused = 0, g_sendFailed = 0;

uint64_t Now() { return ::GetTickCount64(); }

bool Finite(const N::AtvSpawnAskPayload& p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) && std::isfinite(p.yaw);
}

// The drill's red arm: the ask is made and the client's own spawn runs anyway.
bool CancelOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::atv_spawn_cancel_off);
    return off;
}

}  // namespace

void Install(N::Session* session) { g_session = session; }

sg::Verdict OnMenuSpawn(const sg::Call& c) {
    if (!g_session || g_session->role() != N::Role::Client || !c.object || !c.locals || !c.function) return sg::Verdict::Run;
    // The verb's frame: the row it spawns and the transform it spawns at. Resolved again when a world reload has made
    // the function a new object.
    static void* sFn = nullptr;
    static int32_t sPropOff = -1, sXformOff = -1;
    static bool sSaidNoFrame = false;
    if (c.function != sFn) {
        sFn = c.function;
        sPropOff = R::FindParamOffset(c.function, L"prop");
        sXformOff = R::FindParamOffset(c.function, L"InputPin");
    }
    if (sPropOff < 0 || sXformOff < 0) {
        if (!sSaidNoFrame) {
            sSaidNoFrame = true;
            UE_LOGW("atv_spawn_ask: the spawn verb's prop or transform parameter is not found -- a spawn-menu ATV on this "
                    "client stays its own (said once)");
        }
        return sg::Verdict::Run;
    }
    const R::FName prop = *reinterpret_cast<const R::FName*>(c.locals + sPropOff);
    ue_wrap::votv_lib::PropObject obj;
    if (!ue_wrap::votv_lib::PropToObject(prop, c.object, obj) || !obj.objectClass) return sg::Verdict::Run;
    void* atvCls = ue_wrap::object_index::ClassByName(L"ATV_C");
    if (!atvCls || !R::IsDescendantOfAny(obj.objectClass, &atvCls, 1)) return sg::Verdict::Run;

    const auto& x = *reinterpret_cast<const ue_wrap::FTransform*>(c.locals + sXformOff);
    const ue_wrap::FRotator rot = E::QuatToRotator(x.RotX, x.RotY, x.RotZ, x.RotW);
    const N::AtvSpawnAskPayload p{x.TX, x.TY, x.TZ, rot.Yaw};
    const bool sent = g_session->SendReliable(N::ReliableKind::AtvSpawnAsk, &p, sizeof(p));
    ++g_asked;
    if (!sent) ++g_sendFailed;
    const bool cancel = !CancelOff();
    UE_LOGI("atv_spawn_ask: this player's spawn menu took an ATV for (%.0f, %.0f, %.0f) -- asked of the host (sent=%d), "
            "this client's own spawn %s", p.x, p.y, p.z, sent ? 1 : 0, cancel ? "cancelled" : "left to run (the red arm)");
    return cancel ? sg::Verdict::Cancel : sg::Verdict::Run;
}

void OnAsk(N::Session& session, const N::AtvSpawnAskPayload& p, int slot) {
    const char* why = nullptr;
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    void* const body = rp && rp->valid() ? rp->actor() : nullptr;
    ue_wrap::FVector at{};
    const uint64_t now = Now();
    if (!session.IsSlotWorldReady(slot)) why = "its world is not ready";
    else if (!Finite(p)) why = "the place is not finite";
    else if (!body || !E::TryGetActorLocation(body, at)) why = "no body for it here";
    else if (std::hypot(p.x - at.X, p.y - at.Y, p.z - at.Z) > kReachCm) why = "the place is out of its reach";
    else if (g_lastAsk[slot] && now - g_lastAsk[slot] < kAskGapMs) why = "it asked under 3 s ago";
    void* atv = nullptr;
    if (!why) {
        void* const cls = ue_wrap::object_index::ClassByName(L"ATV_C");
        const ue_wrap::FVector loc{p.x, p.y, p.z};
        const ue_wrap::FRotator rot{0.f, p.yaw, 0.f};
        atv = cls ? E::BeginDeferredSpawn(cls, loc, rot) : nullptr;
        if (atv && !E::FinishDeferredSpawn(atv, loc, rot)) atv = nullptr;
        if (!atv) why = "the spawn failed";
    }
    if (why) {
        ++g_refused;
        if (!g_saidRefused[slot]) {
            g_saidRefused[slot] = true;
            UE_LOGW("atv_spawn_ask: slot %d's spawn-menu ATV refused: %s (its first; the rest are counted)", slot, why);
        }
        return;
    }
    g_lastAsk[slot] = now;
    ++g_granted;
    UE_LOGI("atv_spawn_ask: slot %d's spawn-menu ATV made here at (%.0f, %.0f, %.0f) -- the ATV lane announces it",
            slot, p.x, p.y, p.z);
}

uint32_t Asked() { return g_asked; }
uint32_t Granted() { return g_granted; }
uint32_t Refused() { return g_refused; }

void OnDisconnect() {
    for (uint64_t& t : g_lastAsk) t = 0;
    for (bool& b : g_saidRefused) b = false;
    if (g_asked || g_granted || g_refused)
        UE_LOGI("atv_spawn_ask: session over -- %u asked here (%u not sent), %u made, %u refused", g_asked, g_sendFailed,
                g_granted, g_refused);
    g_asked = g_granted = g_refused = g_sendFailed = 0;
}

}  // namespace coop::atv_spawn_ask

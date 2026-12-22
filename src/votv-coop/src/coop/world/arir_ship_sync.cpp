// coop/world/arir_ship_sync.cpp -- see coop/world/arir_ship_sync.h.
//
// arirShip_C (0.9.0n): spawned by trigger_eventt_arirShip_C::runTrigger at a random location and
// rotation. Its BeginPlay plays warparrowFly_Skeleton_Montage, scanline cone, flash light,
// shake_wawa_C camera shake, emitter particles and warpOut audio, then destroys itself; it spawns
// no props or NPCs, and crosses on the world-actor lane (coop/creatures/npc_world_enum). arirShipAppear_C is a level-placed triggerBase_C whose runTrigger plays its
// appear timeline, point light and eff_arirShipAir particles.

#include "coop/world/arir_ship_sync.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <atomic>
#include <cmath>
#include <cstdint>

namespace coop::arir_ship_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;

constexpr const wchar_t* kAppearClass = L"arirShipAppear_C";
UE_FACT_FN(kRowAppearRun,     "arir_ship_sync", L"arirShipAppear_C", L"runTrigger",       Declared);
constexpr int kTagAppear = 0x41525341;  // 'ARSA'
constexpr int32_t kMaxAppears = 8;
constexpr float kNearCm = 500.f;

std::atomic<N::Session*> g_session{nullptr};
bool g_watched = false;
bool g_replayingAppear = false;

N::Session* Running() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() ? s : nullptr;
}

sg::Verdict OnAppearRunPre(const sg::Call& c) {
    N::Session* const s = Running();
    if (c.tag != kTagAppear || !s || s->role() != N::Role::Client || g_replayingAppear) return sg::Verdict::Run;
    return sg::Verdict::Cancel;
}

void OnAppearRunPost(const sg::Call& c) {
    N::Session* const s = Running();
    if (c.tag != kTagAppear || !s || s->role() != N::Role::Host || !s->connected() || !c.object) return;
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(c.object, at)) return;
    N::EventCuePayload p{};
    p.cueId = kCueArirShipAppear;
    p.x = at.X;
    p.y = at.Y;
    p.z = at.Z;
    const bool sent = s->SendReliable(N::ReliableKind::EventCue, &p, sizeof(p));
    UE_LOGI("arir_ship: host arirShipAppear_C ran at (%.0f,%.0f,%.0f) -- EventCue %s",
            at.X, at.Y, at.Z, sent ? "sent" : "not sent");
}

void ReplayClientAppear(const ue_wrap::FVector& at) {
    void* found[kMaxAppears];
    const int32_t n = ue_wrap::world_instances::Find(kAppearClass, found, kMaxAppears);
    void* target = nullptr;
    float bestDist2 = kNearCm * kNearCm;
    for (int32_t i = 0; i < n; ++i) {
        ue_wrap::FVector e{};
        if (!found[i] || !R::IsLive(found[i]) || !E::TryGetActorLocation(found[i], e)) continue;
        const float dx = e.X - at.X, dy = e.Y - at.Y, dz = e.Z - at.Z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 <= bestDist2) {
            bestDist2 = d2;
            target = found[i];
        }
    }
    if (!target && n == 1 && found[0] && R::IsLive(found[0])) target = found[0];
    if (!target) {
        UE_LOGW("arir_ship: no client arirShipAppear_C found near (%.0f,%.0f,%.0f)", at.X, at.Y, at.Z);
        return;
    }
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(target), L"runTrigger"));
    if (!f.valid()) return;
    g_replayingAppear = true;
    const bool ran = ue_wrap::Call(target, f);
    g_replayingAppear = false;
    UE_LOGI("arir_ship: client replayed arirShipAppear_C::runTrigger (ran=%d)", ran ? 1 : 0);
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watched) return;
    g_watched = true;
    if (sg::WatchName(kRowAppearRun, kTagAppear, &OnAppearRunPre, &OnAppearRunPost))
        UE_LOGI("arir_ship: the watch on arirShipAppear_C registered");
    else
        UE_LOGE("arir_ship: the watch on %ls::%ls was refused", (kRowAppearRun).Class(), (kRowAppearRun).Name());
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueArirShipAppear) return false;
    N::Session* const s = Running();
    if (!s || s->role() != N::Role::Client) return true;
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return true;
    ReplayClientAppear(ue_wrap::FVector{p.x, p.y, p.z});
    return true;
}

void OnDisconnect() {
    g_replayingAppear = false;
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::arir_ship_sync

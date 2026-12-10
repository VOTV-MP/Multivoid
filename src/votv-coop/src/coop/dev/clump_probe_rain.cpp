// coop/dev/clump_probe_rain.cpp -- the flesh rain knob of the clump probe; see coop/dev/clump_probe.h (TickRain).

#include "coop/dev/clump_probe.h"
#include "coop/dev/clump_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cstdint>

namespace coop::dev::clump_probe {
namespace {

namespace E = ue_wrap::engine;

// The game's own spawn of the event is daynightCycle's settime branch: BeginDeferredActorSpawnFromClass and
// FinishSpawningActor with FTransform(origin, no rotation, unit scale), collision handling Undefined, and no field
// written (daynightCycle.cpp:747-753 of the BP dump). The event then walks its own 400 steps, one per 0.2 s after a 5 s
// intro, each spawning a clump about the camera (event_fleshRain.cpp:45-92).
constexpr uint64_t kAfterReadyMs = 10000;  // the replay to the joined client has settled
constexpr uint64_t kRainWatchMs = 90000;   // 5 s intro + 400 steps of 0.2 s = 85 s
constexpr const wchar_t* kRainClass = L"event_fleshRain_C";
constexpr const wchar_t* kRainPath = L"/Game/objects/event_fleshRain.event_fleshRain_C";

enum class Phase : uint8_t { WaitReady, Delay, Raining, Done };
Phase    g_phase = Phase::WaitReady;
uint64_t g_phaseAt = 0;

bool On() {
    static const bool on = coop::config::ResolveFlag(coop::config_registry::rows::flesh_rain_now);
    return on;
}

void SpawnRain() {
    void* cls = ue_wrap::object_index::ClassByName(kRainClass);
    if (!cls) cls = ue_wrap::asset_load::LoadObjectByPath(kRainPath);
    g_phase = Phase::Done;
    if (!cls) {
        UE_LOGE("clump_probe: flesh rain class %ls did not resolve; no rain", kRainClass);
        return;
    }
    const ue_wrap::FVector origin;
    const ue_wrap::FRotator none;
    void* const actor = E::BeginDeferredSpawn(cls, origin, none, /*collision=*/0);
    if (!actor || !E::FinishDeferredSpawn(actor, origin, none)) {
        UE_LOGE("clump_probe: flesh rain spawn failed (actor=%p); no rain", actor);
        return;
    }
    ue_wrap::FVector at;
    E::TryGetActorLocation(actor, at);
    UE_LOGI("clump_probe: flesh rain spawned at %.1f %.1f %.1f", at.X, at.Y, at.Z);
    g_phase = Phase::Raining;
    coop::dev::clump_drill::OnRainSpawned();
    g_phaseAt = ::GetTickCount64();
}

}  // namespace

void TickRain(coop::net::Session& session) {
    if (!On() || g_phase == Phase::Done) return;
    if (session.role() != coop::net::Role::Host || !session.running()) {
        if (g_phase == Phase::Delay) g_phase = Phase::WaitReady;
        return;
    }
    const uint64_t now = ::GetTickCount64();
    switch (g_phase) {
    case Phase::WaitReady:
        // The host's own "world ready" is a client's: the first peer whose world is up, as the rig's peer-world-ready says.
        if (!session.AnyWorldReadyPeer()) return;
        g_phase = Phase::Delay;
        g_phaseAt = now;
        UE_LOGI("clump_probe: a peer's world is ready; the rain starts in %llu ms",
                static_cast<unsigned long long>(kAfterReadyMs));
        return;
    case Phase::Delay:
        if (now - g_phaseAt >= kAfterReadyMs) SpawnRain();
        return;
    case Phase::Raining:
        if (now - g_phaseAt < kRainWatchMs) return;
        g_phase = Phase::Done;
        UE_LOGI("clump_probe: DONE");
        coop::dev::clump_drill::OnRainDone();
        return;
    case Phase::Done:
        return;
    }
}

}  // namespace coop::dev::clump_probe

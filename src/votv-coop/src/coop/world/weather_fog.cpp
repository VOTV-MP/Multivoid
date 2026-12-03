// coop/world/weather_fog.cpp -- host-authoritative fog sync; see coop/world/weather_fog.h.

#include "coop/world/weather_fog.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/world/ambient_births.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_singleton.h"

#include <cmath>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <vector>

namespace coop::weather_fog {
namespace {

namespace P  = ue_wrap::profile;
namespace R  = ue_wrap::reflection;
namespace GT = ue_wrap::game_thread;
namespace E  = ue_wrap::engine;
namespace WS = ue_wrap::world_singleton;

UE_FACT_FN(kRowSpawnFog, "weather_fog", L"daynightCycle_C", L"spawnFog", Declared);
// The black fog's eyes: its timer spawns eyer_C creatures round the world, shared-world content a client's copy of the
// fog must not make (refused at the script gate on a client).
UE_FACT_FN(kRowSpawnGhost, "weather_fog", L"blackFog_C", L"spawnGhost", Declared);
namespace sg = ue_wrap::script_gate;
constexpr int kGhostTag = 0x42464731;  // 'BFG1'
bool g_ghostWatch = false;

// Resolved once. spawnFog spawns the fog controller into the cycle's fog slot and drives the
// height-fog density; SetFogDensity pushes the final density into the cycle's height-fog
// component, used by the late-joiner snap so a written density takes effect on the apply
// frame.
void* g_spawnFogFn      = nullptr;
void* g_setFogDensityFn = nullptr;  // the cycle's SetFogDensity (pushes the final density into the height fog)
bool  g_installed  = false;
bool  g_clientInterceptorReg = false;
uint32_t g_dSnaps = 0;   // [dev] host fog states this peer wrote onto its rolling-fog actor (DevRead)

// The client echo-suppress for spawnFog: while false, the client's spawnFog interceptor
// cancels the blueprint body (the client never independently makes fog); ApplyFromHost sets
// it true around its own mirror spawn so that one call passes. The same shape as the rain
// sync's echo-suppress, and atomic to match it.
std::atomic<bool> g_spawnFogEchoSuppress{false};

// The current role, true on a client. The interceptor is gated at runtime on this, not at
// registration, so a process that reconnects with a different role cannot keep suppressing
// (a client-to-host reconnect goes inert on the host). Install updates it every call, before
// the latch early-out.
std::atomic<bool> g_isClient{false};

// The host detector cache and throttle. Game thread only; 0xFF means never sampled.
uint8_t   g_lastHostFogBits = 0xFF;
long long g_lastDetectMs    = 0;

// The client reconcile cache (set by ApplyFromHost, read by TickClientReconcile). The apply's
// clear runs only when the host broadcasts, and a clear and static host never re-broadcasts,
// so a rolling-fog actor that leaked during the pre-suppression connect window (before the
// interceptor latched) would ride out its duration while the host is clear. The heartbeat
// continuously re-asserts host-clear (the MTA weather pulse shape), independent of
// broadcasts. Cheap: a slot pointer read, no object-array walk.
bool      g_haveHostFog        = false;  // received >=1 host fog state
bool      g_lastHostFogActive  = false;  // host's last-known rolling-fog presence (kFogActive)
long long g_lastReconcileMs    = 0;

// The rolling fog actor's begin play delays 0.2 s and then rolls its noise time at random, so a state read before that roll
// carries a time nothing keeps. The script gate sees the roll: the ubergraph resumes at entry 15 after the delay, and its post
// is the event. HOST: the fog is announced once its time is rolled (HostFogRolled). CLIENT: its mirror's own roll is
// followed at once by the host's last time (OnFogGraphPost), so no state needs a second to be right.
UE_FACT_FN(kRowFogGraph, "weather_fog", L"weatherFogController_C", L"ExecuteUbergraph_weatherFogController", Declared);
constexpr int     kFogGraphTag   = 0x46474754;   // 'FGGT'
constexpr int32_t kFogRollEntry  = 15;
bool                    g_graphWatch  = false;
R::ParamOffset          g_graphEntry{L"EntryPoint"};
ue_wrap::CachedObjRef   g_hostRolled;            // HOST: the fog actor whose time has been rolled
bool                    g_rollMoved   = false;   // HOST: a roll since the detector's last pass, which skips its throttle
bool                    g_seedChecked = false;   // HOST: a fog already standing when the watch went live is counted as rolled
struct HostNoise { bool valid = false; float time = 0.f, phase = 0.f, duration = 0.f; };
HostNoise               g_hostNoise;             // CLIENT: the noise of the host's last fog state
bool     g_dRolled = false;                      // [dev] CLIENT: this client's mirror rolled its own time, and what it held after
float    g_dRolledTime = 0.f;
uint32_t g_dRolledSnaps = 0;
float    g_dFirstTime = 0.f;                     // [dev] CLIENT: the time the actor held right after the first host state was written
bool     g_dFirstMirrored = false;               // [dev] CLIENT: that first state made the mirror (its own roll followed)

// The super fog is the game's only live instance of its class, so the 3 Hz fog-edge detector asks the object index for it
// (world_singleton::Find): a cached reference revalidated by slot, and on a miss the class's own instance list, never a
// walk of the object array. The black fog (blackFog_C) is a host roll whose actor fades in, holds, fades out and destroys
// itself, its post-process, whispers and thumps all round the local camera, so a client runs its own copy from the host's
// start edge and runs it out at the host's end edge. Its bit is not polled: the births record announces the actor's birth
// and end (DrainBlackFog), on either role.
// A black fog lives on this peer, by the births record: the actor named by (g_blackObj, g_blackIdx).
bool      g_blackLive = false;
void*     g_blackObj  = nullptr;
int32_t   g_blackIdx  = -1;
std::vector<coop::ambient_births::Event> g_blackEvents;   // reused by every drain
// CLIENT: the host's black fog as last applied, for its edges.
bool      g_lastHostBlack = false;
// CLIENT: the host's super fog as last applied (true once this client's own stands), for its start edge.
bool      g_lastHostSuper = false;
// CLIENT: the host's fog ended and this client's copy is being run out through its own fade (StepBlackEnd). Stage 0 has
// written nothing yet, 1 has written the hold's start, 2 has written the fade-out's.
bool      g_blackEnding = false;
int       g_blackStage  = 0;
bool      g_ghostSettledSaid = false;

long long NowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

// The live super fog; null when none.
void* LiveSuperFog() { return WS::Find(P::name::SuperFogClass); }

// The live black fog; null when none.
void* LiveBlackFog() { return WS::Find(P::name::BlackFogClass); }

bool HostHasSuperFog() { return LiveSuperFog() != nullptr; }

// The births record's word on the black fog, taken every tick on either role (an event nobody takes waits in its queue).
// True when a birth or an end moved whether one lives. An end is taken only for the actor the record names.
bool DrainBlackFog() {
    namespace AB = coop::ambient_births;
    g_blackEvents.clear();
    AB::Drain(AB::Bit(AB::Class::BlackFog), g_blackEvents);
    const bool before = g_blackLive;
    for (const AB::Event& e : g_blackEvents) {
        if (e.kind == AB::Kind::Birth) {
            g_blackObj = e.obj;
            g_blackIdx = e.index;
            g_blackLive = true;
        } else if (e.obj == g_blackObj && e.index == g_blackIdx) {
            g_blackObj = nullptr;
            g_blackIdx = -1;
            g_blackLive = false;
        }
    }
    return g_blackLive != before;
}

// The black fog's own counter `a` (blackFog_C's blueprint): 0 to 1 over `spd` seconds as it
// fades in, then 180 counting down while it holds, then 1 counting down in a second as it fades out, where each step runs
// set() (the post-process alpha, birber->noBirb, and a loop over ambMaster's ambience triggers that does nothing here: the
// master is absent from this build's level) and the last destroys the actor with a at 0, so the destroy's thump is silent
// and noBirb is restored. A DestroyActor from outside runs none of that. The copy is ended through its own path by writing the counter: past the fade-in with a = 1 (the fade-in's
// next step reads it as full and starts the hold), and out of the hold with a = 0 (the hold's next step reads it as spent
// and starts the fade-out). CLIENT, game thread, once per tick while ending.
float* BlackFogCounter(void* bf) {
    static int32_t s_off = -2;
    if (s_off == -2) {
        s_off = R::FindPropertyOffset(R::ClassOf(bf), L"a");
        if (s_off < 0) UE_LOGE("weather_fog: blackFog_C has no counter `a` -- the client's copy ends on its own clock");
    }
    return s_off >= 0 ? reinterpret_cast<float*>(static_cast<uint8_t*>(bf) + s_off) : nullptr;
}

void StepBlackEnd() {
    if (!g_blackEnding) return;
    void* const bf = LiveBlackFog();
    if (!bf) {
        g_blackEnding = false;
        UE_LOGI("weather_fog: this client's black fog ended through its own fade");
        return;
    }
    float* const a = BlackFogCounter(bf);
    if (!a) { g_blackEnding = false; return; }
    if (g_blackStage == 0) {
        if (*a > 1.f) {   // holding: spend the counter, the fade-out follows
            *a = 0.f;
            g_blackStage = 2;
        } else {          // fading in (or already fading out, which this restarts for a second): full, the hold follows
            *a = 1.f;
            g_blackStage = 1;
        }
    } else if (g_blackStage == 1 && *a > 1.f) {
        *a = 0.f;
        g_blackStage = 2;
    }
}

sg::Verdict OnSpawnGhostPre(const sg::Call&) {
    return g_isClient.load(std::memory_order_acquire) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// weather_fog_time_off, the a1 drill's red arm (fog): never set; the client leaves the noise as it rolled it.
bool NoiseOff() {
    static const bool off = ::coop::config::ResolveFlag(::coop::config_registry::rows::weather_fog_time_off);
    return off;
}

// weather_fog_early_off, the a1 drill's red arm (fog): never set; the host announces its fog at the first detector pass after
// the spawn, before its time is rolled. Without it that pass waits on the 3 Hz throttle, and the roll can come first.
bool EarlyAnnounce() {
    static const bool on = ::coop::config::ResolveFlag(::coop::config_registry::rows::weather_fog_early_off);
    return on;
}

// The noise the density rides, and the paces of it and of alpha: the client's own were rolled at random.
void WriteNoise(uint8_t* actorBytes, const HostNoise& n) {
    if (NoiseOff() || !n.valid) return;
    if (std::isfinite(n.time)) *reinterpret_cast<float*>(actorBytes + P::off::WeatherFogController_Time) = n.time;
    if (n.phase > 0.f && std::isfinite(n.phase))
        *reinterpret_cast<float*>(actorBytes + P::off::WeatherFogController_fogPhase) = n.phase;
    if (n.duration > 0.f && std::isfinite(n.duration))
        *reinterpret_cast<float*>(actorBytes + P::off::WeatherFogController_Duration) = n.duration;
}

// The post of the fog actor's ubergraph, every entry: only the one after the begin play's delay is the roll.
void OnFogGraphPost(const sg::Call& call) {
    if (!GT::IsGameThread() || !call.object) return;
    const int32_t off = g_graphEntry.Of(call.function);
    int32_t entry = -1;
    if (off >= 0 && call.locals) std::memcpy(&entry, call.locals + off, sizeof(entry));
    if (entry != kFogRollEntry) return;
    if (!g_isClient.load(std::memory_order_acquire)) {
        g_hostRolled.Set(call.object);
        g_rollMoved = true;
        return;
    }
    if (!g_haveHostFog || !g_lastHostFogActive) return;
    auto* const ab = reinterpret_cast<uint8_t*>(call.object);
    WriteNoise(ab, g_hostNoise);
    g_dRolledTime = *reinterpret_cast<float*>(ab + P::off::WeatherFogController_Time);
    g_dRolledSnaps = g_dSnaps;
    g_dRolled = true;
}

// HOST: has this fog actor's time been rolled, so a state read now carries the time that stays? A fog standing when the watch
// went live was rolled before it (seeded once); with the watch dead there is no event to wait for, and the gate has said so.
bool HostFogRolled(void* actor) {
    if (!actor || !R::IsLive(actor)) return false;
    if (EarlyAnnounce() || g_hostRolled.Is(actor)) return true;
    if (!sg::NameWatchSettled(kRowFogGraph, kFogGraphTag)) return false;
    return !sg::NameWatchLive(kRowFogGraph, kFogGraphTag);
}

// The black fog drill's red arm: the host's weather state never carries the black fog bit.
bool BlackFogLaneOff() {
    static const bool off = ::coop::config::ResolveFlag(::coop::config_registry::rows::blackfog_lane_off);
    return off;
}

// Compute the host's active-fog bits from the live cycle. All reads are cheap: the fog slot is a pointer read, the super fog
// a revalidated index slot, the permanent flag a bool read, the black fog a bool the births record keeps.
// The detector that calls this is a poll, kept for the bits nothing announces: the rolling fog self-destructs with no
// observable function and its slot is a field, and permanentFog is a gamerule field. The super fog is an actor and could
// follow the births record as the black fog does; it is read here, one cached-slot revalidate per pass, until it does.
uint8_t ComputeHostFogBits(void* cycle) {
    using namespace coop::net::fog_flags2;
    auto* b = reinterpret_cast<uint8_t*>(cycle);
    uint8_t f2 = 0;
    if (HostFogRolled(*reinterpret_cast<void**>(b + P::off::AdaynightCycle_fogEventObject)))
        f2 |= kFogActive;
    if (HostHasSuperFog())
        f2 |= kSuperFogActive;
    if (*reinterpret_cast<bool*>(b + P::off::AdaynightCycle_permanentFog))
        f2 |= kPermanentFog;
    if (g_blackLive && !BlackFogLaneOff())
        f2 |= kBlackFogActive;
    return f2;
}

// The spawnFog interceptor; true cancels the blueprint body. Cancels organic spawnFog only on
// a client (so a client-to-host reconnect cannot suppress the host's own fog) and only when
// ApplyFromHost is not mid mirror-spawn. On the host it is a pass-through.
bool OnSpawnFogPreSuppress(void* /*self*/, void* /*params*/) {
    return g_isClient.load(std::memory_order_acquire) &&
           !g_spawnFogEchoSuppress.load(std::memory_order_acquire);
}

}  // namespace

bool Install(bool isHost) {
    // Update the role every call, before the latch early-out: a process can reconnect with a
    // different role, and the interceptor is gated at runtime on it, so it goes inert on the
    // host without re-registration.
    g_isClient.store(!isHost, std::memory_order_release);
    if (!g_ghostWatch && sg::WatchName(kRowSpawnGhost, kGhostTag, &OnSpawnGhostPre, nullptr)) g_ghostWatch = true;
    if (g_ghostWatch && !g_ghostSettledSaid && sg::NameWatchSettled(kRowSpawnGhost, kGhostTag)) {   // registered is not live
        g_ghostSettledSaid = true;
        if (!sg::NameWatchLive(kRowSpawnGhost, kGhostTag))
            UE_LOGE("weather_fog: the watch on blackFog_C spawnGhost is dead -- a client's own black fog spawns its eyes");
    }
    if (!g_graphWatch && sg::WatchName(kRowFogGraph, kFogGraphTag, nullptr, &OnFogGraphPost)) g_graphWatch = true;
    if (g_installed) return true;

    void* cls = R::FindClass(P::name::DaynightCycleClass);
    if (!cls) return false;  // cycle class not loaded yet -- retry next tick.
    const ue_wrap::facts::Resolved spawnFog = ue_wrap::facts::Resolve(kRowSpawnFog);
    g_spawnFogFn = spawnFog.Fn();
    if (!spawnFog) return false;
    // SetFogDensity for the late-joiner density snap; best effort, since an unresolved verb only
    // delays the snapped density to the cycle's next tick.
    if (!g_setFogDensityFn) g_setFogDensityFn = R::FindFunction(cls, P::name::DaynightCycle_setFogDensityFn);

    // Register the spawnFog interceptor once, for both roles (it self-gates on the role, a
    // pass-through on the host). Do not latch installed until it succeeds: a silently dropped
    // registration would leave a client able to make uncommanded fog, so return false to retry.
    if (!g_clientInterceptorReg) {
        if (!GT::RegisterInterceptor(spawnFog, &OnSpawnFogPreSuppress)) {
            UE_LOGW("weather_fog: spawnFog interceptor registration FAILED (table full?) "
                    "-- NOT latching; retry next tick");
            return false;
        }
        g_clientInterceptorReg = true;
        UE_LOGI("weather_fog: spawnFog PRE interceptor registered (@%p; role-gated on "
                "g_isClient + echo-suppressed -- a client never makes uncommanded fog)",
                g_spawnFogFn);
    }

    g_installed = true;
    return true;
}

void ReadHostFogState(void* cycle, coop::net::WeatherStatePayload& out) {
    if (!cycle || !R::IsLive(cycle)) return;
    out.flags2 = ComputeHostFogBits(cycle);
    // The late-joiner snap: stamp the host's current fog level so a joiner matches it at once
    // instead of ramping from zero. The final density is the visible (eased) height-fog density;
    // the rolling-fog actor's alpha is the ramp driver and its strength the per-spawn scale (the
    // thick fog is their product). Alpha and strength stay 0 with no rolling-fog actor, and the
    // receiver then skips the actor snap.
    auto* b = reinterpret_cast<uint8_t*>(cycle);
    out.finalFogDensity = *reinterpret_cast<float*>(b + P::off::AdaynightCycle_finalFogDensity);
    void* actor = *reinterpret_cast<void**>(b + P::off::AdaynightCycle_fogEventObject);
    if (actor && R::IsLive(actor)) {
        auto* ab = reinterpret_cast<uint8_t*>(actor);
        out.fogAlpha    = *reinterpret_cast<float*>(ab + P::off::WeatherFogController_Alpha);
        out.fogStrength = *reinterpret_cast<float*>(ab + P::off::WeatherFogController_Strength);
        out.fogTime     = *reinterpret_cast<float*>(ab + P::off::WeatherFogController_Time);
        out.fogPhase    = *reinterpret_cast<float*>(ab + P::off::WeatherFogController_fogPhase);
        out.fogDuration = *reinterpret_cast<float*>(ab + P::off::WeatherFogController_Duration);
    }
}

void ApplyFromHost(void* cycle, const coop::net::WeatherStatePayload& payload) {
    if (!GT::IsGameThread()) return;
    if (!cycle || !R::IsLive(cycle)) return;
    using namespace coop::net::weather_flags;  // kEnableFog, kEnableSuperfog
    using namespace coop::net::fog_flags2;      // kFogActive, kSuperFogActive, kPermanentFog
    auto* b = reinterpret_cast<uint8_t*>(cycle);

    const bool hostFogActive   = (payload.flags2 & kFogActive)   != 0;
    const bool hostSuperActive = (payload.flags2 & kSuperFogActive) != 0;

    // The cache for the client reconcile heartbeat: a clear and static host will not
    // re-broadcast, so the heartbeat re-asserts host-clear from this snapshot to clear a fog
    // actor that leaked the pre-suppression window.
    g_haveHostFog       = true;
    g_lastHostFogActive = hostFogActive;

    // Rolling fog: assert the host's actor presence (a pulse, no diff-skip).
    void** slot = reinterpret_cast<void**>(b + P::off::AdaynightCycle_fogEventObject);
    const bool clientHasRolling = (*slot != nullptr) && R::IsLive(*slot);
    if (!hostFogActive && clientHasRolling) {
        // Host clear: destroy the client's stray or mirror rolling fog. The cycle's own tick then
        // eases the final density back to the shared time-of-day ambient (the destroyed actor was
        // the only thing pushing the density target up).
        E::DestroyActor(*slot);
        *slot = nullptr;
        UE_LOGI("weather_fog: host CLEAR -> destroyed client rolling-fog actor");
    } else if (hostFogActive) {
        // Host fog: ensure the client's own rolling-fog actor exists (echo-suppressed past the
        // client interceptor), then snap it to the host's current level. Without the snap a fresh
        // mirror actor ramps its density from zero over its duration, minutes, the late joiner's
        // warm-up. Writing the actor's alpha is accepted (a plain accumulator, not timeline-locked)
        // and the actor keeps ramping from the written value, so the mirror tracks the host in
        // lockstep.
        bool spawnedNow = false;
        if (!clientHasRolling && g_spawnFogFn) {
            spawnedNow = true;
            g_spawnFogEchoSuppress.store(true, std::memory_order_release);
            ue_wrap::ParamFrame f(g_spawnFogFn);
            ue_wrap::Call(cycle, f);
            g_spawnFogEchoSuppress.store(false, std::memory_order_release);
            UE_LOGI("weather_fog: host FOG -> mirror-spawned client rolling-fog actor");
        }
        // Copy the host actor's ramp state (alpha the intensity, strength the per-spawn density
        // scale; their product is recomputed by the actor's own tick). Re-read the slot, since the
        // spawn above just populated it. Guard on non-zero, so a host with no actor (a race) does
        // not zero the client's.
        void* actor = *slot;
        if (actor && R::IsLive(actor) &&
            (payload.fogAlpha != 0.f || payload.fogStrength != 0.f)) {
            auto* ab = reinterpret_cast<uint8_t*>(actor);
            *reinterpret_cast<float*>(ab + P::off::WeatherFogController_Alpha)    = payload.fogAlpha;
            *reinterpret_cast<float*>(ab + P::off::WeatherFogController_Strength) = payload.fogStrength;
            // Kept for the mirror's own roll, which comes 0.2 s after its spawn and would otherwise overwrite this write.
            g_hostNoise = {true, payload.fogTime, payload.fogPhase, payload.fogDuration};
            WriteNoise(ab, g_hostNoise);
            if (g_dSnaps == 0) {
                g_dFirstTime = *reinterpret_cast<float*>(ab + P::off::WeatherFogController_Time);
                g_dFirstMirrored = spawnedNow;
            }
            ++g_dSnaps;
        }
        // The visible height-fog density snap is unconditional below: a host-clear apply also pins
        // the client's base haze, not just the fog case.
        UE_LOGI("weather_fog: host FOG snap -> Alpha=%.4f Strength=%.4f time=%.2f phase=%.0f duration=%.0f "
                "finalFogDensity=%.4f", payload.fogAlpha, payload.fogStrength, payload.fogTime, payload.fogPhase,
                payload.fogDuration, payload.finalFogDensity);
    }

    // The black fog: the client's own copy from the host's start edge (or a join while it runs) to its end edge. Its
    // own clock fades it out about when the host's does; a copy that ended first is not made again before the next
    // start edge. Spawned past the births catch, as the rolling fog's mirror is.
    const bool hostBlack = (payload.flags2 & kBlackFogActive) != 0;
    if (hostBlack && !g_lastHostBlack && !LiveBlackFog()) {
        void* cls = ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/blackFog.blackFog_C");
        if (!cls) cls = R::FindClass(P::name::BlackFogClass);
        g_spawnFogEchoSuppress.store(true, std::memory_order_release);
        void* const bf = cls ? E::SpawnActor(cls, E::GetCameraLocation()) : nullptr;
        g_spawnFogEchoSuppress.store(false, std::memory_order_release);
        UE_LOGI("weather_fog: host BLACK FOG -> this client's own black fog %s", bf ? "spawned" : "NOT spawned");
    } else if (!hostBlack && g_lastHostBlack) {
        if (LiveBlackFog()) {
            g_blackEnding = true;
            g_blackStage = 0;
            UE_LOGI("weather_fog: host BLACK FOG ended -> this client's black fog is run out through its own fade");
            StepBlackEnd();
        }
    }
    g_lastHostBlack = hostBlack;

    // Super fog: this client's own fog while the host's stands. Its UFO encounter is the host's (the Thunder Wisp crosses on
    // the world-actor lane, and this copy's spawnUfo is refused on a client, coop/world/spawn_authority). Made at the host's
    // start edge, and latched only once one stands: a spawn that failed is tried again at the host's next state. A stray is
    // destroyed when the host has none; a bounded loop, since the find returns one.
    if (hostSuperActive && !g_lastHostSuper) {
        bool stands = LiveSuperFog() != nullptr;
        if (!stands) {
            void* cls = ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/superFog.superFog_C");
            if (!cls) cls = R::FindClass(P::name::SuperFogClass);
            g_spawnFogEchoSuppress.store(true, std::memory_order_release);
            void* const sf = cls ? E::SpawnActor(cls, ue_wrap::FVector{}) : nullptr;
            g_spawnFogEchoSuppress.store(false, std::memory_order_release);
            UE_LOGI("weather_fog: host SUPER FOG -> this client's own super fog %s", sf ? "spawned" : "NOT spawned");
            stands = sf != nullptr;
        }
        g_lastHostSuper = stands;
    } else if (!hostSuperActive) {
        g_lastHostSuper = false;
    }
    if (!hostSuperActive) {
        for (int k = 0; k < 8; ++k) {
            void* sf = LiveSuperFog();
            if (!sf) break;
            E::DestroyActor(sf);
            UE_LOGI("weather_fog: host CLEAR -> destroyed stray client super-fog actor");
        }
    }

    // The base ambient height-fog density: snap to the host's value unconditionally (also when
    // the host is clear), then push it into the height-fog component. The cycle's clear-weather
    // floor is small but non-zero, and a freshly joined client reads zero until its own tick
    // catches up, so without this the client stays a touch clearer than the host even with no
    // fog actor; in the fog-actor case this is the same value the mirror's ramp targets.
    *reinterpret_cast<float*>(b + P::off::AdaynightCycle_finalFogDensity) = payload.finalFogDensity;
    if (g_setFogDensityFn) {
        ue_wrap::ParamFrame f(g_setFogDensityFn);
        ue_wrap::Call(cycle, f);
    }

    // The config bits: canonical static-config writes (no blueprint listeners need a UFunction
    // fan-out for these), mirroring the host exactly.
    *reinterpret_cast<bool*>(b + P::off::AdaynightCycle_enable_fog)      = (payload.flags  & kEnableFog)      != 0;
    *reinterpret_cast<bool*>(b + P::off::AdaynightCycle_enable_superfog) = (payload.flags  & kEnableSuperfog) != 0;
    *reinterpret_cast<bool*>(b + P::off::AdaynightCycle_permanentFog)    = (payload.flags2 & kPermanentFog)   != 0;
}

void TickClientReconcile(void* cycle) {
    // The client-only backstop: continuously enforce host-clear, so a rolling-fog actor that
    // leaked the pre-suppression connect window (which a clear and static host never
    // re-broadcasts to clear) does not persist as fog lingering around the client. Runs only as
    // the client, only after at least one host fog state, and only when that state was clear,
    // since with host fog the legitimate mirror actor must survive. Cheap: a slot pointer read;
    // throttled to 3 s, since fog is slow.
    if (!GT::IsGameThread()) return;
    if (!g_isClient.load(std::memory_order_acquire)) return;
    DrainBlackFog();   // nothing here reads it; the record's queue is taken so it never waits
    StepBlackEnd();   // a bool read unless the host's black fog just ended
    if (!g_haveHostFog || g_lastHostFogActive) return;  // act only when host known-CLEAR
    if (!cycle || !R::IsLive(cycle)) return;
    const long long now = NowMs();
    if (now - g_lastReconcileMs < 3000) return;
    g_lastReconcileMs = now;

    auto* b = reinterpret_cast<uint8_t*>(cycle);
    void** slot = reinterpret_cast<void**>(b + P::off::AdaynightCycle_fogEventObject);
    if (*slot && R::IsLive(*slot)) {
        E::DestroyActor(*slot);
        *slot = nullptr;
        UE_LOGI("weather_fog: client reconcile -> destroyed stray rolling-fog actor (host is clear)");
    }
}

bool MirrorEchoActive() {
    return g_spawnFogEchoSuppress.load(std::memory_order_acquire);
}

DevFog DevRead() {
    DevFog r;
    r.snaps = g_dSnaps;
    r.firstTime = g_dFirstTime;
    r.firstMirrored = g_dFirstMirrored;
    r.rolled = g_dRolled;
    r.rolledTime = g_dRolledTime;
    r.rolledSnaps = g_dRolledSnaps;
    void* const cycle = WS::Find(P::name::DaynightCycleClass);
    if (!cycle || !R::IsLive(cycle)) return r;
    void* const actor = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(cycle) + P::off::AdaynightCycle_fogEventObject);
    if (!actor || !R::IsLive(actor)) return r;
    auto* const ab = reinterpret_cast<uint8_t*>(actor);
    r.live = true;
    r.hostRolled = g_hostRolled.Is(actor);
    r.time = *reinterpret_cast<float*>(ab + P::off::WeatherFogController_Time);
    r.phase = *reinterpret_cast<float*>(ab + P::off::WeatherFogController_fogPhase);
    r.duration = *reinterpret_cast<float*>(ab + P::off::WeatherFogController_Duration);
    return r;
}

bool DevSpawnFog() {
    void* const cycle = WS::Find(P::name::DaynightCycleClass);
    if (!cycle || !R::IsLive(cycle) || !g_spawnFogFn || g_isClient.load(std::memory_order_acquire)) return false;
    ue_wrap::ParamFrame f(g_spawnFogFn);
    return f.valid() && ue_wrap::Call(cycle, f);
}

bool HostFogStateChanged(void* cycle) {
    const bool blackMoved = DrainBlackFog();   // an event, taken at once: it skips the throttle below
    if (!cycle || !R::IsLive(cycle)) return false;
    // The polled bits are throttled to 3 Hz, never per frame: the super fog is an index-slot revalidate, or the class's own
    // instance list on a miss.
    if (!g_seedChecked && sg::NameWatchLive(kRowFogGraph, kFogGraphTag)) {
        g_seedChecked = true;
        void* const standing = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(cycle) + P::off::AdaynightCycle_fogEventObject);
        if (standing && R::IsLive(standing)) g_hostRolled.Set(standing);
    }
    const bool rolled = g_rollMoved;   // an event, taken at once as the black fog's is
    g_rollMoved = false;
    const long long now = NowMs();
    if (!blackMoved && !rolled && !EarlyAnnounce() && now - g_lastDetectMs < 300) return false;
    g_lastDetectMs = now;

    const uint8_t bits = ComputeHostFogBits(cycle);
    if (bits == g_lastHostFogBits) return false;
    g_lastHostFogBits = bits;
    return true;
}

void OnDisconnect() {
    g_spawnFogEchoSuppress.store(false, std::memory_order_release);
    g_lastHostFogBits = 0xFF;
    g_lastDetectMs    = 0;
    g_lastHostBlack   = false;
    g_lastHostSuper   = false;
    g_blackLive       = false;
    g_blackObj        = nullptr;
    g_blackIdx        = -1;
    g_blackEnding     = false;
    g_seedChecked = false;        // the next session looks again for a fog already standing
    g_hostRolled.Reset();
    g_rollMoved = false;
    g_hostNoise = {};
    g_haveHostFog       = false;  // the next session re-learns the host's fog state
    g_lastHostFogActive = false;
    g_lastReconcileMs   = 0;
    // The installed and registered flags stay set across sessions: the spawnFog function is
    // stable (the same class) and the interceptor self-gates at runtime on the role, which
    // Install refreshes every call, so a reconnect with a different role needs no re-resolve or
    // re-register. The interceptor is also conditional on the echo flag (false outside the
    // apply). The rain sync keeps its interceptor the same way.
}

}  // namespace coop::weather_fog

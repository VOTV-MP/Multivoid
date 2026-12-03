// coop/world/weather_fog.h -- host-authoritative FOG sync.
//
// Fog is not a flag. enable_fog and enable_superfog are persistent CONFIG gates; the ACTIVE
// fog is an event ACTOR -- an AweatherFogController_C in the cycle's fogEventObject slot for
// rolling fog, a live AsuperFog_C found by class for super fog -- each ramping the
// height-fog density over its own Duration from its own tick, then destroying itself. The
// BASE ambient density is shared, time-of-day driven through an identical unsuppressed tick,
// so host-clear to client-clear needs only actor destruction, never a density float.
//
// So the lane asserts the host's ACTOR PRESENCE (MTA CBlendedWeather::DoPulse): flags2
// carries kFogActive, kSuperFogActive and kPermanentFog, the host stamps them, and the
// client suppresses its own spawnFog and asserts what the host reports. The rolling actor
// self-destructs with NO observable UFunction, so the scheduler observers miss the fog END
// and HostFogStateChanged supplies the edge. Super fog: a client runs its own while the host's stands (the Thunder
// Wisp it brings is the host's, coop/world/spawn_authority). docs/events-and-weather.md is the player-facing page.

#pragma once

#include <cstdint>

namespace coop::net { struct WeatherStatePayload; }

namespace coop::weather_fog {

// Resolve spawnFog off daynightCycle_C and, on the CLIENT only, register the
// echo-suppressed spawnFog PRE interceptor (so the client never spawns fog except
// when ApplyFromHost asks). The clear is a plain K2_DestroyActor (no SetFogDensity:
// density settles to the shared ambient via the cycle's own ReceiveTick), so
// spawnFog is the only fog UFunction we resolve. Idempotent; safe every
// NetPumpTick. Returns true once spawnFog is resolved.
bool Install(bool isHost);

// HOST: stamp the active-fog bits into payload.flags2 from the live cycle -- kFogActive (fogEventObject is non-null),
// kSuperFogActive (a live AsuperFog_C), kPermanentFog (the gamerule) and kBlackFogActive (a live AblackFog_C, from the
// births record's birth and end, not a poll). Called from weather_sync::ReadCycleState. Game thread. The super fog is a
// revalidated index slot, never an array walk.
void ReadHostFogState(void* cycle, coop::net::WeatherStatePayload& out);

// CLIENT receiver: assert the host's fog state on the local cycle (MTA DoPulse,
// no diff-skip). Rolling fog: host clear + client actor live -> destroy + null
// the slot; host fog + client none -> echo-suppressed spawnFog(). Super fog:
// the client's own while the host's stands, a stray destroyed when it has none. Always mirror enable_fog /
// enable_superfog / permanentFog. Game thread. Called from weather_sync::ApplyFromHost.
void ApplyFromHost(void* cycle, const coop::net::WeatherStatePayload& payload);

// CLIENT per-tick reconcile heartbeat, throttled internally to about 3 s. When the host's
// last-known fog state was CLEAR, destroys any stray rolling-fog actor in the cycle's
// fogEventObject slot: the MTA DoPulse backstop for an actor that leaked the
// pre-suppression connect window, which a clear and static host never re-broadcasts to
// clear. Self-gates to the client and host-clear; no-op otherwise. Game thread. Called from
// weather_sync::TickConnect. Every tick it also steps the end of the client's black fog (each tick, not throttled).
void TickClientReconcile(void* cycle);

// HOST per-tick fog-edge detector (the bits nothing announces are THROTTLED internally to ~3 Hz; the super fog is
// a revalidated index slot, no array walk; a black fog's birth or end skips the throttle). Returns true when the host's (kFogActive,
// kSuperFogActive, kPermanentFog, kBlackFogActive) tuple CHANGED since the last fire, so
// weather_sync re-broadcasts the (now fog-updated) state. This catches the
// rolling actor's silent self-destruct END that the scheduler observers miss.
// Game thread.
bool HostFogStateChanged(void* cycle);

// [dev], for the a1 drill alone (game thread). What this peer's rolling-fog actor holds (`live` false with no actor) and how
// many host fog states it has written onto one (`snaps`; 0 on the host).
struct DevFog {
    bool     live = false;
    float    time = 0.f;      // the noise's input
    float    phase = 0.f;     // its pace
    float    duration = 0.f;  // alpha's
    uint32_t snaps = 0;
    bool     hostRolled = false;   // HOST: the actor's noise time has been rolled (the gate saw it), so it is what stays
    float    firstTime = 0.f;      // CLIENT: the time its actor held right after the first host state was written
    bool     firstMirrored = false;  // CLIENT: that state made the mirror, so its own roll follows (`rolled`)
    bool     rolled = false;       // CLIENT: its mirror has rolled its own time since the process began
    float    rolledTime = 0.f;     // what the time held at that roll, once the host's was written over it
    uint32_t rolledSnaps = 0;      // the host states written by then
};
DevFog DevRead();

// [dev], HOST: the cycle's own spawnFog, as its scheduler would call it. False on a client or with no cycle.
bool DevSpawnFog();

// Disconnect hook: clear the echo-suppress flag + the cached host detector state.
void OnDisconnect();

// True while ApplyFromHost is mid mirror-spawn -- the spawnFog echo window. Read by
// coop/world/weather_event_births so the wire-commanded fog-controller birth passes the
// client birth-catch.
bool MirrorEchoActive();

}  // namespace coop::weather_fog

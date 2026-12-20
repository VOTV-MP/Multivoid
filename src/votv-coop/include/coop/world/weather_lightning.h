// coop/world/weather_lightning.h -- lightning strike sync.
//
// Discrete-event broadcast of lightningStrike_C spawns. The strike destroys itself (InitialLifeSpan
// = 10 on its blueprint CDO), so there is no teardown wire; the client's own lightning never fires,
// suppressed at the scheduler by weather_sync's timerLightning interceptor. Only the spawn LOCATION
// crosses the wire.
//
// The host's Func patch on UGameplayStatics::FinishSpawningActor (ufunction_hook) sees every finished
// spawn, a Blueprint's own (the weather's, a height analyzer's, the church's bolt) as well as one
// through ProcessEvent, and broadcasts each lightningStrike_C's location. The host's receive edge
// refuses a client's copy; on a client the world event dispatcher posts Apply() to the game thread,
// which re-spawns the actor there through the BeginDeferred + FinishSpawn pair.
//
// Depends only on the UGameplayStatics CDO, the lightning class and the spawn UFunctions' param
// offsets; TryResolve is idempotent and may succeed before the cycle is live.

#pragma once

namespace coop::net { class Session; struct LightningStrikePayload; }

namespace coop::weather_lightning {

// Set the session pointer (atomic; reads in the observer callback acquire
// it). Called from weather_sync::Install on every re-entry so the observer
// always sees the current session. Pass nullptr to clear (e.g. after Stop).
void SetSession(coop::net::Session* session);

// Resolve the UGameplayStatics CDO + the BeginDeferred / FinishSpawn UFunctions + the
// lightningStrike_C class + the ActorClass / SpawnTransform param offsets. Idempotent -- fields are
// cached on first success. Returns true when every dependency is resolved (safe to register the
// observer / call Apply). The strike class is waited for at the cost of one index lookup; a part of
// the engine's spawn path that does not resolve refuses the lane for the process, said once.
bool TryResolve();

// HOST-only: install the post hook on FinishSpawningActor if not already installed AND
// TryResolve() succeeded. Returns true once settled for the process: the hook is on, or its patch
// was refused (said once). False while TryResolve or the row is unresolved, asked again at no
// cost. Safe to call every net-pump tick.
bool RegisterHostObserver();

// Receiver: spawn lightningStrike_C at the wire-received location via the standard BeginDeferred +
// FinishSpawn UGameplayStatics pair. The host-only sender check belongs to the world event
// dispatcher (senderPeerSlot == 0), not to this function. Game thread only. No-op if TryResolve has
// not succeeded.
void Apply(const coop::net::LightningStrikePayload& payload);

// Disconnect hook: clears the session pointer. The FinishSpawningActor patch stays for the process (a
// Func patch has no unpatch); with no session, or as a client, its callback sends nothing. Called
// from weather_sync::OnDisconnect.
void OnDisconnect();

}  // namespace coop::weather_lightning

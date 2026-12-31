// ue_wrap/devices/drone.h -- standalone engine access for the VOTV delivery DRONE (Adrone_C).
// Principle-7 engine-wrapper layer (NO network/coop state). coop::drone_sync drives the
// host-authoritative pose mirror through here.
//
// Adrone_C : AActor (direct) is the SINGLETON delivery drone (one per save, world-placed; NOT the
// player-piloted recon Aprop_rdrone_C). Its flight is a per-tick BP float integrator in ReceiveTick
// (Damping/Speed/Pitch/vecForce vs a world Spline) -- reproducing it bit-exact on a remote is fragile,
// so we HOST-AUTHORITATIVELY stream the resolved actor TRANSFORM and the client mirrors it kinematically
// (SuppressTick stops the client drone's own ReceiveTick so it can't fly on its own + fight the stream --
// the npc/clump mirror discipline). The drone flies by forces on its root sphere (`coll`), which carries
// the actor, so actor-level TryGetActorLocation/SetActorLocation is the transform.
//
// Identity = SINGLETON (the world singleton's drone_C; both peers load the same placed drone). It has
// no top-level Key (its key lives inside Data) -- but a singleton needs no key. State we read: Active
// (dormant<->flying).

#pragma once

#include "ue_wrap/core/types.h"  // FVector, FRotator

namespace ue_wrap::drone {

// Resolve Adrone_C + the Active offset. Idempotent; true once resolved. Game thread.
bool EnsureResolved();

// The singleton delivery drone actor, or nullptr if not present: the world singleton's drone_C
// (world_singleton::Find, answered by the object index, never an array walk). Game thread.
void* Find();

// Active -- TRUE while the drone is flying a delivery (false = dormant/parked).
bool IsActive(void* drone);

// The drone's world transform (loc + full rotation -- it leans and pitches in flight), read from memory:
// its root component's relative location and rotation, which are its world ones while the root hangs
// from nothing -- always, for the delivery drone, which moves itself and carries the sack, never the
// other way round. An attached root is read through the engine instead. False on null or an unread
// pose. Game thread.
bool ReadPose(void* drone, FVector& loc, FRotator& rot);

// CLIENT mirror: snap the drone to the streamed transform, in one move.
bool DriveMirror(void* drone, const FVector& loc, const FRotator& rot);

// CLIENT mirror: stop the drone's own ReceiveTick (its flight integrator) so it can't fly on its
// own + fight the host stream -- the client drone is ALWAYS a mirror -- and take its root sphere out
// of the simulation. The flight is forces on that sphere, so with the tick off and the body still
// simulated, gravity and the motion it had pulled the copy off every streamed pose between two
// writes, which showed as a drone shaking and turning in place. Idempotent at the engine level. True when
// the root is out of the simulation and the tick is off afterwards (taken out now, or not simulating to begin
// with); false when the root does not read as a primitive or the engine refused either call, with nothing
// left changed, so the caller asks again. Game thread.
bool SuppressTick(void* drone);

// Restore the drone's ReceiveTick and its simulated root (on disconnect, so single-player flight
// works again). Game thread.
void RestoreTick(void* drone);

// ---- FX mirroring ----------------------------------------------------------------------------
// The CLIENT suppresses the drone's ReceiveTick, which also kills the tick-driven FX: the
// rotor-wash DUST (eff_droneDust) and the delivery "items ready" alarm cue (audio_alarm +
// light_alarm). The drone's tick sphere-traces 2000uu down each tick and
// (1) SetActive(hit, false) on an IsActive!=hit edge,
// (2) K2_SetWorldLocation's eff_droneDust to the ground hit -- the component is bAbsoluteLocation
// with NO relative offset, so unmoved it sits at WORLD ORIGIN (invisible: frustum-culled fixed
// bounds), and (3) SetFloatParameter('dust', 1 - dist/2000) (a [0,1] RateScale). The PS is
// EmitterLoops=1/20s -- it self-completes and needs the per-tick IsActive!=want re-arm. So the
// HOST streams the FX bits + the dust component's world location in DroneState (about 20 Hz while
// Active or the dust is on, and as they change) and the CLIENT replays the BP's exact three calls per packet (ApplyDustMirror). The
// alarm cue fires on the canTakeOff false->true edge (drone within 25cm of its drop).

// stateBits packing (DroneStatePayload.stateBits): bit0 = dust active, bit1 = canTakeOff (arrived /
// the interaction gate), bit2 = hasSack (cargo aboard / the action-option prerequisite), bit3 =
// leaveAfter5min (the delivery drone's five-minute departure setting).
inline constexpr uint8_t kFxDust     = 0x01;
inline constexpr uint8_t kFxArrived  = 0x02;
inline constexpr uint8_t kFxHasSack  = 0x04;
inline constexpr uint8_t kFxLeaveAfter5min = 0x08;

// Drone's leave mode: true means leave after five minutes, false means wait indefinitely.
bool ReadLeaveAfter5min(void* drone, bool& out);
bool WriteLeaveAfter5min(void* drone, bool value);

// HOST: read the synced drone state into the packed stateBits byte:
// eff_droneDust's bIsActive bit (what its IsActive returns), canTakeOff, hasSack and leaveAfter5min,
// all from memory with no engine call. Game thread.
uint8_t ReadFxBits(void* drone);

// HOST: read eff_droneDust's world location (the BP pins it to its ground-trace hit per tick) for
// the DroneState stream. False if the FX refs / the component are unavailable. Game thread.
bool ReadDustAnchor(void* drone, FVector& out);

// CLIENT mirror: replay the BP's per-tick dust update from the streamed state -- SetActive on an
// IsActive!=on edge (also re-arms the self-completing 20s system), pin the component to `anchor`,
// write the 'dust' intensity (1 - dist/2000). Call per received DroneState packet. Game thread.
void ApplyDustMirror(void* drone, bool on, const FVector& anchor);

// CLIENT mirror: play the delivery "items ready" alarm cue once (audio_alarm.Activate). Call on the
// canTakeOff rising edge. Game thread.
void PlayArrivalCue(void* drone);

// CLIENT mirror: show/hide the arrival signal light (light_alarm). On while parked-with-cargo. GT.
void SetSignalLight(void* drone, bool on);

// CLIENT mirror: write the interaction-gate fields (canTakeOff, hasSack) onto the
// mirror drone so a PARKED drone is interactable (else the gate prints "drone is in motion" + offers
// no options -- the suppressed tick never sets them). Game thread.
void WriteGateFields(void* drone, bool canTakeOff, bool hasSack);

// CLIENT mirror: the sack the drone draws (its `sack` skeletal mesh) shown or hidden. The host's dropSack hides it as it
// clears hasSack, and the client's suppressed tick and its unrun dropSack never do, so the mirror follows the host's
// hasSack. A component call only when the visibility differs. False when the mesh does not resolve. Game thread.
bool SetSackVisible(void* drone, bool visible);

// The hanging sack's sway. The drone's `sackPhys` body swings from `sackConstraint`, and its ReceiveTick hands the distance between
// the two to the sack mesh's animation (droneSackAnim's `offset` and `angle`), which bends the drawn sack by it.
struct SackSway {
    FVector offset{};    // the body's place less the constraint's, world axes
    float   angle = 0;   // their yaws' difference
};
// The sway of the body itself, and the one the animation draws. False when a part does not resolve. Game thread.
bool ReadSackBodySway(void* drone, SackSway& out);
bool ReadSackDrawnSway(void* drone, SackSway& out);
// CLIENT mirror: the hand-over the suppressed tick no longer makes: the body's sway into the animation. A body farther from the
// constraint than any swing is one a load or a jump of the drone left behind: it is put back under it, at rest. Game thread.
bool DriveSackSway(void* drone);

// The sack mesh's visibility as this copy of the drone has it. False when the mesh does not resolve. Game thread.
bool IsSackVisible(void* drone, bool& visible);

// HOST: the drone's own dropSack (its menu's "take the sack off": hasSack false, the mesh hidden, the sack prop spawned).
// False when the call did not dispatch. Game thread.
bool DropSack(void* drone);

// CLIENT mirror: point the mirror drone's container field at the already-prop-mirrored cargo
// container (Aprop_inventoryContainer_drone_C) so openPropInv opens it. Idempotent. Game thread.
void RepointContainer(void* drone);

// HOST: the drone stands at its far end with nothing under way: flyingType is -1, which its sale and its empty order queue
// both leave. Game thread.
bool IsIdle(void* drone);

// HOST: the drone's own checkOrders: it flies out with the first order waiting, or stays idle. False when the call did not
// dispatch. Game thread.
bool CheckOrders(void* drone);

// The container (Aprop_inventoryContainer_drone_C) the drone's `container` field names, or null when the field
// is null or dead. Game thread.
void* ContainerOf(void* drone);

// The drone a droneSellLocation_C instance names through its `drone` field, or null when it is null or dead.
// Game thread.
void* OfSellLocation(void* sellLocation);

}  // namespace ue_wrap::drone

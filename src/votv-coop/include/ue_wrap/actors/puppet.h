// ue_wrap/actors/puppet.h -- the remote player's visible body: an unpossessed mainPlayer_C spawned
// inert (no controller, input blocked, its per-screen systems neutered), wearing the local
// player's skin and AnimBP, and driven by us: its CharacterMovement velocity and mode from the
// streamed pose, its head from the streamed look target. The same AnimBP serves the kerfur NPCs,
// so the kerfur head and body drives live here too. Every function is game thread only.

#pragma once

#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"  // BeforeFinishFn

namespace ue_wrap::puppet {

// The local player's third-person skin asset (mainPlayer_C::mesh_playerVisible's USkeletalMesh);
// nullptr if unresolvable.
void* GetMeshPlayerVisibleAsset(void* mainPlayerPawn);

// The local player's mesh_playerVisible component (the skin and anim source); nullptr if none.
void* GetMeshPlayerVisibleComponent(void* mainPlayerPawn);

// The AnimBP class the local player's body runs, read off its mesh_playerVisible component
// (its AnimClass): the live component is the source of truth, and the generated class does
// not resolve by leaf name. nullptr if none.
void* GetMeshPlayerVisibleAnimClass(void* mainPlayerPawn);

// The inherited ACharacter::Mesh slot, mesh_playerVisible's AttachParent: on
// mainPlayer_C it carries its own kel body overlapping mesh_playerVisible 1:1, so a custom skin
// on the latter stays covered unless this one is hidden. nullptr if none.
void* GetNativeBodyMeshComponent(void* mainPlayerActor);

// The USkeletalMesh asset a skinned component holds (a raw field read); null-safe.
void* GetComponentSkeletalMeshAsset(void* skinnedComponent);

// Spawn the puppet: AmainPlayer_C with inertPawn (AutoPossessPlayer and AutoPossessAI zero,
// input blocked), the given skin and AnimClass copied onto its mesh_playerVisible (the class
// default may carry no skin; the game applies it at save load; a null skin or AnimClass keeps the
// class's own, which needs no local player), its GameMode pointer
// nulled and the gamemode's mainPlayer restored after BeginPlay, the post-process components
// destroyed and the first-person arms hidden. The actor, or nullptr; logs a local-vs-puppet
// AnimBP state diff. `beforeFinish` and `ctx` go to engine::SpawnActor: the callback runs on the
// deferred actor before its BeginPlay and is not called when the spawn returns null before the
// actor exists; a null result after it ran means the finish failed and the begun actor is
// destroyed, so the caller undoes what the callback set.
void* SpawnPuppet(const FVector& loc, void* skeletalMeshAsset, void* animClass,
                  engine::BeforeFinishFn beforeFinish = nullptr, void* ctx = nullptr);

// Hand in who is a puppet: the head-look state gate, which fires for every body of the shared AnimBP, writes only
// where `isPuppetBody(ctx, actor)` is true, and writes nothing until a test is handed in. Game thread.
void SetPuppetBodyTest(bool (*isPuppetBody)(void* ctx, void* actor), void* ctx);

// The puppet's USkeletalMeshComponent (the first such child), cached per actor; nullptr if none.
void* GetSkeletalMeshComponent(void* puppetActor);

// Drive the puppet's head to a world look point, so it shows where the remote player is looking:
// the kerfur AnimBP's native lookAt/customLookAt path on the puppet's own AnimInstances, written
// on both rendered bodies (mesh_playerVisible and the ACharacter::Mesh slot each carry one);
// customLookAt stops the AnimBP re-aiming at the local camera each tick. The caller reconstructs
// the target from the streamed camera yaw and pitch. No-op until an AnimInstance resolves.
void DriveHeadLookAtWorld(void* puppetActor, const FVector& worldTarget);

// The kerfur AnimBP's ATV seat pose (`isOnAtv`, the pose a kerfur rides in) on both of the puppet's rendered bodies.
// Class-gated like the head look; false when neither body's AnimInstance takes it. Game thread.
bool SetOnAtv(void* puppetActor, bool on);

// The same flag on an NPC kerfur's own body: the AnimInstance of its native ACharacter::Mesh slot, where the kerfur's
// Blueprint writes it. Class-gated; false when that AnimInstance is not a kerfur AnimBP or does not resolve. Game thread.
bool SetNpcOnAtv(void* npcActor, bool on);

// The same flag read back: `out` is true when every rendered body's AnimInstance that took the read holds `isOnAtv`.
// False, `out` untouched, when neither body's AnimInstance reads. Game thread.
bool GetOnAtv(void* puppetActor, bool& out);

// Where one body's AnimBP state machine stands on the seat pose (`isOnAtv` only asks for it; the machine's update takes
// it and blends into it): the engine's own UAnimInstance getters, read on the AnimInstance of `skelMeshComp` (a puppet's
// mesh_playerVisible or ACharacter::Mesh, or a kerfur NPC's ACharacter::Mesh). `inAtvState` is the
// machine's current state being atvState (it turns true when the blend starts), `inStateSec` the time the machine has spent in
// that state, and `crossfadeSec` the longer crossfade of its two transitions. The pose has applied when inAtvState and
// inStateSec >= crossfadeSec. False, `out` untouched, when the AnimInstance is not a kerfur AnimBP, no state machine of its class
// reports normalState or atvState (ue_wrap/actors/anim_state_machine), or a getter does not
// resolve. Game thread.
struct SeatPoseState {
    bool inAtvState = false;
    float inStateSec = 0.f, crossfadeSec = 0.f;
};
bool ReadSeatPoseState(void* skelMeshComp, SeatPoseState& out);

// The kerfur AnimBP variables beside the seat pose, as one body's AnimInstance holds them: `isOnAtv`, the leg-IK gate and the
// IK floor offset added to bone `center`. False, `out` untouched, when the component's AnimInstance is not a kerfur AnimBP or
// a field does not resolve. Game thread.
struct BodyAnimVars {
    bool isOnAtv = false, useLegIK = false;
    FVector offsetCenter{};
};
bool ReadBodyAnimVars(void* skelMeshComp, BodyAnimVars& out);

// A read-only probe of the puppet's head-look state: the LookAt clamps and alphas, the AnimBP
// gate flags, and the world rotation of the head and neck bones. The LookAt nodes live inside
// the AnimBP state `lookAtPlayer`, exited when lookingAtPlayer flips false, so with the
// state-gate hook installed it must read true on every sample. Game thread.
struct PuppetHeadLookProbe {
    float headClampDeg = 0.f;    // FAnimNode_LookAt head node LookAtClamp (class-default 45)
    float neckClampDeg = 0.f;    // neck node LookAtClamp (class-default 45, Alpha 0.5)
    float headWorldYaw = 0.f;    // 'head' bone world yaw (deg)
    float headWorldPitch = 0.f;  // 'head' bone world pitch (deg)
    float neckWorldYaw = 0.f;    // 'neck' bone world yaw (deg)
    // The gate flags: why the head-look turns off.
    float headAlpha = -1.f;      // head LookAt node SkelCtl_Alpha (1.0 = active; 0 = look bypassed)
    float neckAlpha = -1.f;      // neck LookAt node SkelCtl_Alpha (0.5 native)
    bool  lookingAtPlayer = false;  // AnimBP lookingAtPlayer (dot-product gate: observer in front?)
    bool  customLookAt = false;     // our drive still pinned? (true = our lookAt wins; false = BUA reclaimed)
    bool  haveClamp = false;
    bool  haveHead  = false;
    bool  haveNeck  = false;
    bool  haveGates = false;     // alpha + lookingAtPlayer + customLookAt read off the AnimInstance
};
bool ReadPuppetHeadLookProbe(void* puppetActor, PuppetHeadLookProbe& out);

// How far, in degrees, the puppet's visible head is turned from `worldTarget`: the angle between the head bone's own Z axis,
// which the AnimBP's LookAt node turns to its target, and the line from the bone to the target. False when the body has no
// live kerfur AnimInstance or the bone does not read. Game thread.
bool HeadLookOffDeg(void* puppetActor, const FVector& worldTarget, float& outDeg);

// Diagnostic: log the live AnimInstance's key pose-driver variables off a SkeletalMeshComponent,
// on the local body and on the puppet, to see which differs. Null-safe.
void DumpAnimState(const wchar_t* label, void* skeletalMeshComponent);

// Diagnostic: dump the kerfur AnimBP's FAnimNode_LookAt instances and every FAnimNode_ModifyBone's
// bone and alpha, the nodes that drive the head. Null-safe; once at puppet spawn.
void DumpKerfurHeadGraph(void* skeletalMeshComponent);

// Write the puppet's CharacterMovement state (Velocity and MovementMode) from a streamed pose:
// the AnimBP's update pulls Velocity from the pawn's movement component for the locomotion
// blend, so a puppet with no velocity written stays in idle (the AnimBP reads no MovementMode).
// A direct memory write, no dispatch on the per-tick interp. `inAir` selects MOVE_Falling
// or MOVE_Walking. No-op on a null or dead actor or CMC.
void DriveCharacterMovement(void* puppetActor,
                            const FVector& worldVelocity,
                            bool inAir);

// The player puppet's sprint knob: MaxWalkSpeed at the class default (walking) or twice it
// (sprinting), mirroring mainPlayer's native updateSpeed; the footstep volume reads MaxWalkSpeed,
// not Velocity. Separate from DriveCharacterMovement, which NPC mirrors share with their own
// MaxWalkSpeed.
void DriveSprintWalkSpeed(void* puppetActor, bool sprinting);

// True iff `actor` is an ACharacter whose CMC reports MOVE_Falling (the wire's in-air bit); the
// same raw read as DriveCharacterMovement, so gameplay code never touches the offset. False on a
// null or dead actor or CMC.
bool ReadCharacterIsFalling(void* actor);

// True iff `actor` is an ACharacter whose bIsCrouched is set (the crouch its own Crouch made). False on a null or dead
// actor, or a class without the bit.
bool ReadCharacterIsCrouched(void* actor);

// The capsule half height the character's movement gives it while crouched (CrouchedHalfHeight), or 0 when it cannot be
// read. Game thread.
float ReadCharacterCrouchedHalfHeight(void* actor);

// Whether `actor`'s CMC reports MOVE_Walking (not falling, swimming, flying or none): the state the game's
// save test names "not in mid air". False, `walking` untouched, on a null or dead actor or CMC.
bool ReadCharacterIsWalking(void* actor, bool& walking);

// `actor`'s CharacterMovement as it stands: MovementMode (MOVE_None 0, Walking 1, NavWalking 2, Falling 3, ...) and
// Velocity (world, cm/s). False, outs untouched, on a null or dead actor or CMC.
bool ReadCharacterMovement(void* actor, uint8_t& mode, FVector& velocity);

// `actor`'s CharacterMovement MaxStepHeight (cm): the tallest ledge the character walks up without a jump, read from
// the live property. False, `out` untouched, on a null or dead actor or CMC, or a CMC that declares none. Game thread.
bool ReadCharacterMaxStepHeight(void* actor, float& out);

// ---- kerfur head-look ----
// The kerfur AnimBP (shared by the NPCs and the player puppets) aims the head and neck at its
// `lookAt` member (a world FVector), which its update recomputes from the local camera
// each tick unless `customLookAt` is set, so head-look is per peer by default; the NPC
// sync streams the host's resolved target. Both functions are gated on the kerfur-family AnimBP
// class, so a non-kerfur actor is a safe no-op.

// Host read: a live kerfur NPC's resolved head-look world target (its AnimBP lookAt), off the
// ACharacter::Mesh AnimInstance; false if not a live kerfur or unresolved.
bool ReadKerfurLookAt(void* npcActor, FVector& outWorldTarget);

// Client drive: point a kerfur-family mirror's head at a streamed world target (writes lookAt
// and sets customLookAt, so the mirror's own update stops overwriting it). No-op unless a live
// kerfur.
void DriveKerfurLookAt(void* npcActor, const FVector& worldTarget);

// The kerfur body's facing: the actor BP rotates its Mesh component's world yaw toward the local
// player, decoupled from the root, and a mirror's actor tick is off, so the host reads the
// resolved yaw and the client drives it. Kerfur-family only; DriveKerfurBodyYaw after
// SetActorRotation.
bool ReadKerfurBodyYaw(void* npcActor, float& outYaw);
void DriveKerfurBodyYaw(void* npcActor, float yaw);

// Park an ACharacter-derived puppet so the network SetActorLocation drive is authoritative: the
// CharacterMovement tick off (no gravity or velocity integration fighting the drive) and the
// actor tick off (no BP ReceiveTick; for an NPC mirror that is its AI). The AnimBP still ticks on
// the mesh and reads the CMC velocity we write. Applied to NPC mirrors; the player puppet's own
// spawn parks its ticks directly (puppet_spawn.cpp). No-op on a null or dead actor.
void DisableCharacterTicks(void* actor);

// The CMC-only park: the movement tick off, the actor tick left on, for a mirror whose
// ReceiveTick is per-viewer cosmetic (wisp_C fade, bob, shy despawn) while the pose lane owns
// position. The CMC-computed landing gate (CurrentFloor) then stays stale, so the pose lane
// drives that edge itself (ue_wrap::wisp::DriveWispLanding). No-op on a null or dead actor, and on one
// that is no Character.
void DisableMovementTick(void* actor);

// The body's own flame (mainPlayer_C.burningEffect) switched on or off -- the component alone, never
// ignite, its damage loop, its pain sound or its camera turn, which are the owner's. False when the
// component does not resolve or the switch could not be dispatched; nothing reads its state back.
// Game thread.
bool SetBurningFlame(void* mainPlayerActor, bool on);

}  // namespace ue_wrap::puppet

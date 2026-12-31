// ue_wrap/engine/engine_pawn.h -- the controller half of a pawn: possession, control rotation, the
// view target and the camera. Engine-wrapper layer (principle 7): each call marshals one UFunction
// call or one reflected field access, with no gameplay, network or coop state. Game thread unless
// a declaration says otherwise. Implementation: src/ue_wrap/engine/engine_pawn.cpp.

#pragma once

#include "ue_wrap/core/types.h"

namespace ue_wrap::engine {

// APawn::GetController; nullptr if none.
void* GetController(void* pawn);

// APawn::GetLastMovementInputVector: the movement input the last movement update took, so a held move key reads
// non-zero even with the body pushing against a wall. False, `out` untouched, when it did not dispatch. Game thread.
bool TryGetLastMovementInput(void* pawn, FVector& out);

// AController::GetControlRotation: the mouse-look view rotation; (0,0,0) on failure. Game thread.
FRotator GetControlRotation(void* controller);

// Direct write of AController::ControlRotation, at the sdk_profile.h offset; the engine reads it
// next tick, and
void SetControlRotation(void* controller, const FRotator& rot);

// APlayerController::AddYawInput: adds to the frame's look input, which the engine drops while look input is ignored.
// False when it does not resolve or the dispatch failed. Game thread.
bool AddYawInput(void* playerController, float val);

// APlayerController::SetViewTargetWithBlend: repoint the view to `newViewTarget` over `blendTime`
// seconds. Game thread.
bool SetViewTargetWithBlend(void* playerController, void* newViewTarget, float blendTime);

// APlayerController::FOV: the view's field of view locked at `fovDeg` over whatever the camera asks; 0 unlocks it. False on a
// null controller or a call that did not dispatch. Game thread.
bool SetLockedFov(void* playerController, float fovDeg);

// The view camera's world location and rotation (APlayerCameraManager); zero on failure. Game
// thread.
FVector GetCameraLocation();

FRotator GetCameraRotation();

// Where the view is and its full horizontal angle in degrees, whatever the player looks through. False when either did not
// read; both are then unwritten. Game thread.
bool TryGetView(FVector& loc, float& fovDeg);

// The camera manager ACTOR's own world location and rotation, not its POV cache: what a Blueprint's
// GetPlayerCameraManager->K2_GetActorLocation / GetActorForwardVector reads (the whiteboard's lineTrace). False when no
// camera manager is found or a read did not run; both are then zero. Game thread.
bool TryGetCameraActorPose(FVector& loc, FRotator& rot);

// What MakePawnInert did: Made (the pawn was written), NotAPawn (null or a non-pawn actor; nothing written),
// Unresolved (the Pawn class could not be looked up, so no actor could be judged; nothing written).
enum class PawnInertResult { Made, NotAPawn, Unresolved };

// A pawn begun by a deferred spawn and not yet finished is made inert: AutoPossessPlayer, AutoPossessAI and
// AutoReceiveInput zeroed, bBlockInput set, AIControllerClass nulled, so its BeginPlay takes no controller of
// either kind and no local input, and nothing that asks the class for a default controller gets one. It looks up
// the Pawn class and nothing else. Must run between the begin and the finish of the spawn. Game thread.
PawnInertResult MakePawnInert(void* deferredPawn);

// AActor::K2_DestroyActor. Game thread.
bool DestroyActor(void* actor);

}  // namespace ue_wrap::engine

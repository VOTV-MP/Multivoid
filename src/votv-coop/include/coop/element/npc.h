// coop/element/npc.h -- the Npc Element subclass. Host-spawn, host-destroy, no per-frame
// ownership transfer.
//
// The lifecycle has three seams: `coop::npc_world_enum` enrols each creature's birth on the host (a
// catch on UGameplayStatics::BeginDeferredActorSpawnFromClass, drained a tick later: allocate, bind,
// broadcast EntitySpawn), `coop::shared_births` refuses a guest's own births on the same function,
// and `coop::npc_sync`'s PRE observer on K2_DestroyActor destroys the Npc and broadcasts
// EntityDestroy.

// The CLIENT mirror interpolates a SUBSET of RemotePlayer's pose (pos + yaw + speed + stateBits; no
// pitch/headYawDelta/vitals/ragdoll/mesh-offset): each EntityPose entry calls SetTargetNpcPose
// (advance-before-rebase, which keeps the interp from starving) and npc_mirror::TickClientNpcs
// calls Tick() every frame to drive the transform + CMC.Velocity so the NPC's own AnimBP animates.
// The HOST Npc never interpolates -- it reads the live actor (npc_sync::TickPoseStream). Drive in
// src/coop/creatures/npc_pose_drive.cpp; the alpha bookkeeping is the shared coop::LerpWindow
// RemotePlayer owns too.

#pragma once

#include "coop/element/element.h"
#include "coop/element/lerp_window.h"
#include "ue_wrap/core/types.h"  // FVector

#include <cstdint>

namespace coop::net { struct EntityPoseSnapshot; }

namespace coop::element {

class Npc : public Element {
public:
    Npc() : Element(ElementType::Npc) {}

    // CLIENT mirror: a fresh EntityPose entry for this eid. Opens a LERP window toward the
    // new pose (or snaps on the first packet / a teleport). Game thread only.
    void SetTargetNpcPose(const coop::net::EntityPoseSnapshot& snap);

    // CLIENT mirror: every frame -- advance the interp, and push the pose to the engine when it
    // differs from what was last written there. No-op until a pose arrives + the actor is live.
    // Game thread only.
    // `apply` false: the interpolation advances and the change waits for a frame that applies it (npc_mirror_pace).
    void Tick(bool apply = true);
    // The newest pose's position, where the mirror is heading.
    const ue_wrap::FVector& TargetPosition() const { return targetPos_; }

    // CLIENT mirror: the interpolation has arrived and no change waits for a frame that applies it.
    bool Reached() const { return !dirty_ && !window_.IsOpen(); }

    // CLIENT mirror: the place this copy is shown at, as its drive last advanced it. False before its first pose. Game
    // thread only.
    bool TryGetShownPosition(ue_wrap::FVector& out) const {
        if (!hasPose_) return false;
        out = curPos_;
        return true;
    }

    // Wisp mirror: a swarm or coloured wisp's fade-in fires at a tick-driven landing edge a CMC-parked
    // mirror can never compute (CurrentFloor stays stale) -- the pose drive replays it
    // (ue_wrap::wisp::DriveWispLanding) once the streamed pose reads grounded. Armed by the mirror's
    // install for the wisp rows of coop/creatures/npc_mirror_families.
    void MarkWispMirror() { isWispMirror_ = true; }

    // Floor mirror: a class whose own tick reads CharacterMovement's CurrentFloor (the deer's body lean) keeps that tick on
    // its mirror, whose movement tick stays parked, so nothing refreshes the floor. The pose drive asks the engine for it
    // (ue_wrap::character_floor) each time the mirror has moved kFloorRefreshCm from the last ask. Armed by npc_mirror at
    // materialization for the classes whose row says so.
    void MarkFloorMirror() { refreshesFloor_ = true; }

    // A killer wisp's copy: its parked tick is what puts the ends of its beams at its limbs, so the pose drive runs that
    // step (ue_wrap::wisp::PlaceBeamEnds) in each frame that applies the pose. Armed by its row, as the two above.
    void MarkBeamMirror() { placesBeams_ = true; }

    // A class whose graph turns its mesh apart from the actor (the meshTurns column of npc_mirror_families): the host
    // streams the mesh's world yaw of such an element, and the copy's drive writes it to the mesh. Said once, at the bind.
    void MarkMeshTurns() { meshTurns_ = true; }
    bool MeshTurns() const { return meshTurns_; }

private:
    void AdvanceInterp();   // advance the open window to now (mirrors RemotePlayer::AdvanceInterp)
    bool ApplyToEngine();   // the place and turn + DriveCharacterMovement; false if a transform write failed
    void RefreshFloor(void* actor);  // a floor mirror: the engine's floor at curPos_, when the mirror has moved enough

    // Receiver-side interpolation state (game thread only; the engine path is single-threaded).
    ue_wrap::FVector curPos_{};
    float            curYaw_       = 0.f;
    float            curSpeed_     = 0.f;   // not interpolated -- the AnimBP blends locomotion
    uint8_t          curStateBits_ = 0;     // not interpolated -- snapped (bit 0 = in air)
    ue_wrap::FVector targetPos_{};
    float            targetYaw_      = 0.f;
    ue_wrap::FVector errorPos_{};            // cached (target - cur) at packet arrival; applied dAlpha/frame
    float            errorYaw_       = 0.f;
    float            curBodyYaw_     = 0.f;   // interpolated VISIBLE-body (ACharacter::Mesh) world yaw
    float            targetBodyYaw_  = 0.f;   //   (driven onto the mirror mesh each frame after the actor's own turn)
    float            errorBodyYaw_   = 0.f;   //   cached (target-cur) at packet; applied dAlpha/frame (shortest-arc)
    coop::LerpWindow window_;                // shared interp timing (same one RemotePlayer owns)
    ue_wrap::FVector curLookAt_{};           // streamed kerfur head-look WORLD target (NOT interpolated --
    bool             hasLookAt_      = false; //   the native FAnimNode_LookAt smooths it via its own InterpSpeed)
    bool             hasBodyYaw_     = false; // bodyYaw valid (a kerfur, or a mesh that turns) -> drive the mesh world yaw
    bool             meshTurns_      = false; // the class's graph turns its mesh apart from the actor
    uint8_t          kerfState_      = 0;     // streamed kerfur command (enum_kerfurCommand) -- snapped, drives the
                                              //   AnimBP state machine on the parked mirror
    bool             hasKerfState_   = false; //   valid iff the host sent it (kerfur-family only)
    bool             hasPose_        = false;  // first packet snaps
    bool             dirty_          = true;   // unapplied change to push to the engine
    bool             isWispMirror_   = false;  // wisp mirror: replay the landing edge (fade-in)
    bool             wispLanded_     = false;  //   ... one-shot latch (drive succeeded)
    bool             placesBeams_    = false;  // killer wisp mirror: its beams' ends follow its limbs
    bool             refreshesFloor_ = false;  // floor mirror: CurrentFloor is asked for as the pose moves it
    bool             hasFloorAt_     = false;  //   ... a refresh has taken, at floorAt_
    ue_wrap::FVector floorAt_{};               //   ... the place of the last refresh that took

    // What ApplyToEngine last wrote, and onto which actor, so a pose identical to it costs
    // nothing: the host's rotation re-sends a mirror that lies still (an eggvasion's 121 eggs) the
    // same pose, and each re-send reopened the interpolation window and re-teleported the actor
    // every frame. A mirror's tick and its CMC's are parked, so nothing else moves it between two
    // writes; a rebound actor differs, so it is written.
    struct Applied {
        void*            actor = nullptr;
        ue_wrap::FVector pos{}, lookAt{};
        float            yaw = 0.f, speed = 0.f, bodyYaw = 0.f;
        uint8_t          stateBits = 0, kerfState = 0;
        bool             hasLookAt = false, hasBodyYaw = false, hasKerfState = false;
    } applied_;
    bool SameAsApplied(void* actor) const;
    void RememberApplied(void* actor);
};

}  // namespace coop::element

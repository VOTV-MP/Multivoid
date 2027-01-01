// coop/creatures/npc_pose_drive.cpp -- the CLIENT-mirror pose interpolator + engine drive for
// coop::element::Npc. See coop/element/npc.h. A SUBSET of remote_player.cpp (pos + yaw +
// speed + stateBits; no pitch/headYawDelta/vitals/ragdoll/mesh-offset).
//
// The interp is the proven advance-before-rebase shape (the interp-starvation fix,
// the mirror starved of interpolation): SetTargetNpcPose advances the open window FIRST,
// then rebases. The drive writes the mirror's transform + CMC.Velocity/MovementMode so the
// NPC's OWN AnimBP animates natively (NPCs are ACharacter subclasses with the same CMC layout
// as the player puppet). The mirror's CMC tick is parked at spawn (npc_mirror) so this drive
// is authoritative -- no integration fight.

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/npc_ride.h"
#include "coop/element/npc.h"

#include "coop/net/protocol.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/actors/character_floor.h"  // Refresh -- the floor a floor mirror's own tick reads
#include "ue_wrap/actors/creature_body.h"   // DriveMeshYaw -- a mesh that turns apart from the actor
#include "ue_wrap/actors/kerfur.h"   // DriveKerfurState -- host-authoritative command state
#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/actors/wisp.h"     // DriveWispLanding -- the fade-in edge on a wisp mirror

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>

namespace coop::element {
namespace {

namespace E   = ue_wrap::engine;
namespace Pup = ue_wrap::puppet;
namespace R   = ue_wrap::reflection;

uint64_t NowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}
// Shortest-arc delta in degrees, (-180, 180] -- avoids the 359->1 "long way round" spin (MTA).
float OffsetDegrees(float fromDeg, float toDeg) {
    float d = std::fmod(toDeg - fromDeg, 360.f);
    if (d > 180.f)  d -= 360.f;
    if (d < -180.f) d += 360.f;
    return d;
}

constexpr int   kInterpWindowMs  = 75;     // same as RemotePlayer (the proven jitter window)
constexpr float kSnapBaseCm      = 1000.f; // > one window's legal motion -> a real teleport, snap
constexpr float kSnapPerSpeedSec = 0.5f;
// A floor mirror's floor is asked for again once it has moved this far from where it was last asked: a sweep per 25 cm of
// travel while it walks, none while it stands.
constexpr float kFloorRefreshCm  = 25.f;

}  // namespace

void Npc::SetTargetNpcPose(const coop::net::EntityPoseSnapshot& snap) {
    const ue_wrap::FVector tgtPos{snap.x, snap.y, snap.z};

    // Head-look: store the streamed lookAt (a WORLD target, independent of the pos interp --
    // the native FAnimNode_LookAt node smooths it via its own InterpSpeed, so no LERP here).
    // Refreshed on EVERY packet (incl. a head-only turn with a stationary body), so the mirror
    // tracks the host kerfur's gaze at ~sendHz. Cleared when the host stops sending it.
    hasLookAt_ = (snap.stateBits & coop::net::kEntityPoseBitHasLookAt) != 0;
    if (hasLookAt_) curLookAt_ = ue_wrap::FVector{snap.lookAtX, snap.lookAtY, snap.lookAtZ};

    // Body-facing: the visible-body (ACharacter::Mesh) world yaw, interpolated like the actor
    // yaw (shortest-arc) and driven onto the mirror mesh in ApplyToEngine. Cleared -> body interp
    // term goes to a no-op when the host stops sending it (only a kerfur and a mesh that turns apart set the bit).
    hasBodyYaw_ = (snap.stateBits & coop::net::kEntityPoseBitHasBodyYaw) != 0;
    if (!hasBodyYaw_) errorBodyYaw_ = 0.f;

    // Host-authoritative kerfur command (snapped, not interpolated -- it selects the AnimBP state,
    // not a pose). Applied in ApplyToEngine onto the parked mirror (which runs no AI so nothing
    // fights the write). Non-kerfur NPCs never set the bit -> hasKerfState_ stays false.
    hasKerfState_ = (snap.stateBits & coop::net::kEntityPoseBitHasKerfurState) != 0;
    if (hasKerfState_) kerfState_ = snap.kerfState;

    // First packet OR a teleport (error beyond the snap threshold) -> SNAP, no LERP across.
    const float dx = tgtPos.X - curPos_.X, dy = tgtPos.Y - curPos_.Y, dz = tgtPos.Z - curPos_.Z;
    const float distErr = std::sqrt(dx * dx + dy * dy + dz * dz);
    const float snapThresh = kSnapBaseCm + kSnapPerSpeedSec * snap.speed;
    if (!hasPose_ || distErr > snapThresh) {
        curPos_ = tgtPos;
        curYaw_ = snap.yaw;
        curSpeed_ = snap.speed;
        curStateBits_ = snap.stateBits;
        targetPos_ = tgtPos;
        targetYaw_ = snap.yaw;
        errorPos_ = ue_wrap::FVector{};
        errorYaw_ = 0.f;
        if (hasBodyYaw_) { curBodyYaw_ = snap.bodyYaw; targetBodyYaw_ = snap.bodyYaw; errorBodyYaw_ = 0.f; }
        window_.Close();  // frozen at target (snapped)
        hasPose_ = true;
        dirty_ = true;
        return;
    }

    // Advance-before-rebase (load-bearing -- the interp-starvation fix): bring curPos_ to NOW
    // using the STILL-OPEN window's cached error BEFORE overwriting the target/error below.
    AdvanceInterp();

    targetPos_ = tgtPos;
    targetYaw_ = snap.yaw;
    curSpeed_ = snap.speed;          // not interpolated -- the AnimBP blends locomotion
    curStateBits_ = snap.stateBits;  // snapped
    errorPos_.X = tgtPos.X - curPos_.X;
    errorPos_.Y = tgtPos.Y - curPos_.Y;
    errorPos_.Z = tgtPos.Z - curPos_.Z;
    errorYaw_ = OffsetDegrees(curYaw_, snap.yaw);
    if (hasBodyYaw_) { targetBodyYaw_ = snap.bodyYaw; errorBodyYaw_ = OffsetDegrees(curBodyYaw_, snap.bodyYaw); }
    window_.Open(NowMs(), kInterpWindowMs);
    dirty_ = true;
}

void Npc::AdvanceInterp() {
    if (!window_.IsOpen()) return;  // no window open -- frozen at target
    bool arrived = false;
    const float dAlpha = window_.Advance(NowMs(), &arrived);  // shared alpha/dAlpha bookkeeping
    curPos_.X += errorPos_.X * dAlpha;
    curPos_.Y += errorPos_.Y * dAlpha;
    curPos_.Z += errorPos_.Z * dAlpha;
    curYaw_     += errorYaw_     * dAlpha;
    curBodyYaw_ += errorBodyYaw_ * dAlpha;  // no-op when errorBodyYaw_ == 0, i.e. not tracking
    dirty_ = true;
    if (arrived) {
        curPos_ = targetPos_;  // exact arrival (kills float drift over the window)
        curYaw_ = targetYaw_;
        curBodyYaw_ = targetBodyYaw_;
    }
}

void Npc::Tick(bool apply) {
    void* actor = GetActor();
    if (!actor || !HoldsLive(actor)) return;  // unbound / GC'd mirror
    if (!hasPose_) return;  // no pose yet -- leave the mirror at its spawn transform
    AdvanceInterp();
    if (dirty_ && apply) {
        dirty_ = false;
        // Remembered only when the transform write took, so a failed write is tried again.
        if (!SameAsApplied(actor) && ApplyToEngine()) RememberApplied(actor);
    }
    // Whether or not the pose moved: the limbs do, by the animation.
    static const bool s_noBeams = coop::config::ResolveEnum(coop::config_registry::rows::wisp_red) == "no_beams";
    if (placesBeams_ && apply && !s_noBeams) ue_wrap::wisp::PlaceBeamEnds(actor);
    // Wisp mirror: replay the native landing edge (landed=true + dir(true) -> the fade-in the wisp
    // gates behind a CMC-tick-computed CurrentFloor read its parked CMC can never produce).
    // Grounded-per-host = drive; retried each frame until the class resolves, whether or not the pose
    // moved (also covers a joiner mirroring an already-landed wisp: its first pose reads grounded).
    static const bool s_noFade = coop::config::ResolveEnum(coop::config_registry::rows::wisp_red) == "no_fade";
    if (!s_noFade && isWispMirror_ && !wispLanded_ && !(curStateBits_ & coop::net::kStateBitInAir))
        wispLanded_ = ue_wrap::wisp::DriveWispLanding(actor);
}

bool Npc::SameAsApplied(void* actor) const {
    const Applied& a = applied_;
    if (a.actor != actor) return false;
    if (a.pos.X != curPos_.X || a.pos.Y != curPos_.Y || a.pos.Z != curPos_.Z) return false;
    if (a.yaw != curYaw_ || a.speed != curSpeed_ || a.stateBits != curStateBits_) return false;
    if (a.hasLookAt != hasLookAt_ || a.hasBodyYaw != hasBodyYaw_ || a.hasKerfState != hasKerfState_)
        return false;
    if (hasLookAt_ && (a.lookAt.X != curLookAt_.X || a.lookAt.Y != curLookAt_.Y || a.lookAt.Z != curLookAt_.Z))
        return false;
    if (hasBodyYaw_ && a.bodyYaw != curBodyYaw_) return false;
    if (hasKerfState_ && a.kerfState != kerfState_) return false;
    return true;
}

void Npc::RememberApplied(void* actor) {
    applied_ = Applied{actor, curPos_, curLookAt_, curYaw_, curSpeed_, curBodyYaw_, curStateBits_,
                       kerfState_, hasLookAt_, hasBodyYaw_, hasKerfState_};
}

void Npc::RefreshFloor(void* actor) {
    if (hasFloorAt_) {
        const float dx = curPos_.X - floorAt_.X, dy = curPos_.Y - floorAt_.Y, dz = curPos_.Z - floorAt_.Z;
        if (dx * dx + dy * dy + dz * dz < kFloorRefreshCm * kFloorRefreshCm) return;
    }
    // The creature drill's red arm: a floor mirror's floor is never refreshed, so the drill's lean term must FAIL.
    static const bool s_redNoDeerFloor =
        coop::config::ResolveEnum(coop::config_registry::rows::ambient_creature_red) == "no_deer_floor";
    if (s_redNoDeerFloor) return;
    // The location write has landed, so the capsule is where the sweep starts: an ACharacter's capsule is its root.
    if (!ue_wrap::character_floor::Refresh(actor, curPos_)) return;  // not taken: asked again at the next pose
    floorAt_ = curPos_;
    hasFloorAt_ = true;
}

bool Npc::ApplyToEngine() {
    void* actor = GetActor();
    if (!actor) return false;
    // A kerfur the host rides on an ATV is seated on this copy by coop::npc_ride, through its own sitOnCar: the stream
    // waits (no location, rotation, floor, CMC or Mesh yaw write) and only the head and the command state are driven.
    if (coop::npc_ride::HoldsPose(GetId())) {
        if (hasLookAt_) Pup::DriveKerfurLookAt(actor, curLookAt_);
        if (hasKerfState_) ue_wrap::kerfur::DriveKerfurState(actor, kerfState_);
        return true;
    }
    // NPC capsule centre IS the actor pivot (the host streams the actor's location, the mirror is the
    // same class spawned at the same place) -- no mesh-offset reconstruction (unlike RemotePlayer).
    const bool moved = E::SetActorLocationAndRotation(actor, curPos_, ue_wrap::FRotator{0.f, curYaw_, 0.f});
    // A write that changes nothing may answer false, and then the mirror stands where its floor is asked for.
    ue_wrap::FVector at{};
    if (refreshesFloor_ && (moved || (E::TryGetActorLocation(actor, at) && at.X == curPos_.X && at.Y == curPos_.Y &&
                                      at.Z == curPos_.Z)))
        RefreshFloor(actor);
    // Drive the mirror's OWN CMC so its AnimBP reads the right Velocity (the native locomotion
    // path -- the same fields the host NPC's possessed CMC carries; the AnimBP reads no
    // MovementMode, which is written beside it). Reconstruct planar
    // velocity from the streamed body-yaw + speed magnitude.
    const float yawRad = curYaw_ * 0.01745329252f;  // PI/180
    const ue_wrap::FVector vel{ std::cos(yawRad) * curSpeed_, std::sin(yawRad) * curSpeed_, 0.f };
    const bool inAir = (curStateBits_ & coop::net::kStateBitInAir) != 0;
    Pup::DriveCharacterMovement(actor, vel, inAir);
    // Aim the mirror's head and neck at the host's streamed look target. Writes the kerfur
    // AnimBP `lookAt` + sets customLookAt=true so the mirror's own BUA stops auto-aiming at the
    // LOCAL player camera (the desync this fixes). Class-gated inside -> safe no-op on non-kerfur
    // NPCs. Re-asserted with every pose write, so a moving gaze tracks (customLookAt persists once set).
    if (hasLookAt_) Pup::DriveKerfurLookAt(actor, curLookAt_);
    // Drive the VISIBLE body facing -- set the mirror's ACharacter::Mesh WORLD yaw to the
    // host's streamed (interpolated) value. MUST be AFTER the actor's write above (moving the actor
    // root re-bases this child mesh's world transform). The mirror's actor tick is off, so the
    // kerfur BP never overwrites it -> no gate flag needed. The kerfur's write is class-gated inside; a mesh that turns
    // apart from the root (meshTurns_) takes the yaw as sent.
    if (hasBodyYaw_) {
        Pup::DriveKerfurBodyYaw(actor, curBodyYaw_);
        if (meshTurns_) ue_wrap::creature_body::DriveMeshYaw(actor, curBodyYaw_);
    }
    // Write the host-authoritative kerfur command so the parked mirror's AnimBP state machine matches
    // the host (the mirror runs no AI -> it can't pick its own). Class-gated inside -> safe no-op on
    // non-kerfur NPCs.
    if (hasKerfState_) ue_wrap::kerfur::DriveKerfurState(actor, kerfState_);
    return moved;
}

}  // namespace coop::element

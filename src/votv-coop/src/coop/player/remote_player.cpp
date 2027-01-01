// coop/player/remote_player.cpp -- one remote player's puppet: spawned in front of the local
// player wearing the announced skin, driven by the streamed pose through a linear interpolation
// window (MTA's CClientPed shape), with the body-yaw hold, the head look, the flashlight cone,
// the footsteps, the hurt flash and the ragdoll display.

#include "coop/player/remote_player.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"

#include "coop/dev/atv_riders_arm.h"
#include "coop/dev/puppet_head_probe.h"
#include "coop/player/body_pointer.h"
#include "coop/player/client_model.h"
#include "coop/player/local_body.h"
#include "coop/player/skin_registry.h"
#include "coop/player/skin_effects.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_events.h"
#include "coop/player/puppet_seat.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_hurt_flash.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

namespace coop {

namespace P = ue_wrap::profile;
namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace Pup = ue_wrap::puppet;

namespace {

// steady_clock millis; one clock everywhere keeps the interpolation deterministic under
// wall-clock changes.
uint64_t NowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

// The shortest-arc delta in degrees, in (-180, 180] (MTA's GetOffsetDegrees), so the puppet never
// spins the long way round.
float OffsetDegrees(float fromDeg, float toDeg) {
    float d = std::fmod(toDeg - fromDeg, 360.f);
    if (d > 180.f)  d -= 360.f;
    if (d < -180.f) d += 360.f;
    return d;
}

// The riders drill's red `ragdoll_restore_off`: the ragdoll stops (the end, the display lost under it, a failed or timed-out
// rise) tell the seat owner nothing.
bool RagdollRestoreOff() {
    static const bool off = coop::dev::atv_riders_arm::Is("ragdoll_restore_off");
    return off;
}

// How far the game lowers a crouched player's camera under its upright place over the capsule's centre (mainPlayer's
// crouchRoot, 0 upright and -45 crouched). A player who gets up from a fall is crouched until they press the key.
constexpr float kCrouchedEyeDropCm = 45.f;

float Dist3(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

}  // namespace

void RemotePlayer::OnBeforeFinish(void* ctx, void* actor) {
    auto* const self = static_cast<RemotePlayer*>(ctx);
    // The slot is captured while the puppet is known live; valid() uses IsLiveAt, plain IsLive is
    // defeated by a recycled address.
    self->actor_ = actor;
    self->internalIdx_ = R::SlotOf(actor);
    if (self->pendingSlot_ != players::kPeerIdUnknown)
        players::Registry::Get().RegisterPuppet(self->pendingSlot_, self);
}

bool RemotePlayer::Spawn(const std::string& skinName, uint8_t peerSlot) {
    slot_ = players::kPeerIdUnknown;
    if (peerSlot != players::kPeerIdUnknown && peerSlot >= players::kMaxPeers) {
        UE_LOGW("RemotePlayer::Spawn: peer slot %u is out of range", static_cast<unsigned>(peerSlot));
        return false;
    }
    // The local peer's slot never takes a puppet; Registry::RegisterPuppet refuses it too, as the
    // backstop. An unknown local id (not yet assigned) lets any slot through.
    if (peerSlot != players::kPeerIdUnknown && peerSlot == players::Registry::Get().LocalPeerId()) {
        UE_LOGW("RemotePlayer::Spawn: peer slot %u is the local peer's", static_cast<unsigned>(peerSlot));
        return false;
    }
    // A pointer left by an earlier world never reads as this call's.
    actor_ = nullptr;
    internalIdx_ = {};
    ResetBurning();   // a new body owes no flame state to the one before it
    ForgetBase();     // nor a base: a world change leaves the old body invalid with no Destroy
    // Nor a fall: the display's latches reset, so a peer whose bit is still set is a rising edge at its next pose and rises
    // again on this puppet as a late join.
    ragdoll_.TeardownForDestroy();
    // Registry::Local() first (controller-filtered: the genuine local, not a puppet, which is also
    // a mainPlayer_C); FindObjectByClass as the fallback during the splash and pre-possession
    // window, where no controller is attached and no puppet exists yet. Without it Spawn failed
    // every tick through boot and the net pump's retries let the connect-edge cascade balloon RSS.
    void* local = players::Registry::Get().Local();
    if (!local) {
        local = R::FindObjectByClass(P::name::MainPlayerClass);
        // The fallback must keep the registry's world-currency test: after a world change the dead
        // world's pawn is still in the array and slot-live for seconds, and "the pre-possession
        // window" is indistinguishable from mid-teardown from the inside.
        if (local) {
            if (void* const cur = ue_wrap::world_identity::CurrentWorld()) {
                if (ue_wrap::world_identity::WorldOf(local) != cur) local = nullptr;
            }
        }
    }
    if (!local) {
        UE_LOGW("RemotePlayer::Spawn: no local mainPlayer_C (not in gameplay yet)");
        return false;
    }

    // The wire carries the source's actor pose; the puppet is written as received. Its first
    // placement is in front of the local player, so an unreadable one defers the spawn as no player
    // does.
    ue_wrap::FVector loc{};
    if (!E::TryGetActorLocation(local, loc)) {
        UE_LOGW("RemotePlayer::Spawn: the local mainPlayer_C's location could not be read");
        return false;
    }

    // Placed a couple of metres in front of the local player and facing them, so it is in view at
    // once; the first real pose snaps away from this placement.
    ue_wrap::FVector fwd = E::GetActorForwardVector(local);
    loc.X += fwd.X * 250.f;
    loc.Y += fwd.Y * 250.f;

    // The kel baseline comes from local_body's pristine capture, not the local pawn's live mesh,
    // which may itself be skin-swapped (every "dr_kel" puppet would wear our custom skin). The live
    // read is the fallback only before the capture, a tick or two during which the pawn is still
    // unswapped.
    void* skin = coop::local_body::NativeBodyMesh();
    if (!skin) skin = Pup::GetMeshPlayerVisibleAsset(local);
    if (!skin) {
        UE_LOGE("RemotePlayer::Spawn: could not read local skin asset");
        return false;
    }
    void* animClass = Pup::GetMeshPlayerVisibleAnimClass(local);

    // The puppet wears the name skin_shown decided (docs/players.md): where this machine lacks a pak, that is its
    // wearer's backup. Every converter pak shares the kerfurOmegaV1 skeleton, so the local AnimClass drives it. The raw
    // mesh swap here is only for a skin that goes on whole, so a body whose picture did not load is never half dressed.
    if (!coop::client_model::IsNativeSkin(skinName) && coop::client_model::CanWearSkin(skinName) &&
        !coop::skin_effects::Waits(skinName)) {
        if (void* customMesh = coop::client_model::GetSkinMesh(skinName)) {
            skin = customMesh;
            UE_LOGI("RemotePlayer::Spawn: skin '%s' -> mesh %p (anthro AnimClass %p kept)",
                    skinName.c_str(), customMesh, animClass);
        }
    }

    // The puppet transform is the wire pose unchanged, with no actor-level offset: both ends are
    // mainPlayer_C, so the mesh chains are identical by class. The +Y-forward mesh shim lives
    // inside mesh_playerVisible's BP-authored relative yaw on both ends (applying it again at the
    // actor doubled it), and the -halfH mesh Z composes on both. A spawn-time chain measurement
    // raced the BP construction on a world-fresh client and sank the puppet by halfH into the
    // floor, where the engine's depenetration fought the per-tick SetActorLocation.
    // The actor is kept, and registered when a slot is given, inside the spawn (OnBeforeFinish), so
    // its BeginPlay sees a registered puppet.
    pendingSlot_ = peerSlot;
    void* const spawned = Pup::SpawnPuppet(loc, skin, animClass, &RemotePlayer::OnBeforeFinish, this);
    if (!spawned) {
        // A null result with actor_ set is a finish that failed after the callback ran: the begun
        // actor is already destroyed, and what the callback registered is undone. With actor_ unset
        // the spawn returned before the callback and nothing changed.
        if (actor_ && pendingSlot_ != players::kPeerIdUnknown)
            players::Registry::Get().ClearPuppet(pendingSlot_);
        actor_ = nullptr;
        internalIdx_ = {};
        pendingSlot_ = players::kPeerIdUnknown;
        UE_LOGE("RemotePlayer::Spawn: SpawnPuppet failed");
        return false;
    }
    pendingSlot_ = players::kPeerIdUnknown;
    body_pointer::OnBodyMade(spawned);

    // Complete the skin (the atlas texture on both body components) after both SetSkeletalMesh
    // writes, so a later mesh swap cannot reset the override; ApplySkinToBody's mesh writes are
    // idempotent here.
    appliedSkin_.clear();
    if (!ApplySkin(skinName) && !coop::client_model::IsNativeSkin(skinName)) ApplySkin(coop::skins::kNativeSkinName);

    // Resolve the hurt tint's functions and names now, so the first flash walks no object array.
    E::ResolveHurtTintCalls();

    // A chain diagnostic, not a measurement in use: a settled puppet chain is -halfH, and a
    // world-fresh spawn may log ~0 while the BP composes; a future game version that changes the
    // authored chain shows here.
    if (void* puppetMesh = Pup::GetSkeletalMeshComponent(actor_)) {
        const float halfH       = E::GetActorCharacterHalfHeight(local);
        const float puppetMeshZ = E::GetComponentLocation(puppetMesh).Z;
        ue_wrap::FVector puppetLoc{};
        const bool puppetRead   = E::TryGetActorLocation(actor_, puppetLoc);
        const float puppetActorZ = puppetLoc.Z;
        UE_LOGI("RemotePlayer::Spawn: chain diag -- halfH=%.2f puppet(meshZ=%.2f actorZ=%.2f%s "
                "chain=%.2f); offset is ANCHORED 0 (class-identical chains)",
                halfH, puppetMeshZ, puppetActorZ, puppetRead ? "" : " (unread)", puppetMeshZ - puppetActorZ);
    }

    // The anim drive: the puppet is a mainPlayer_C, so its AnimBP's update reads the puppet's own
    // CharacterMovement velocity; that component's tick is parked at spawn, so nothing else
    // writes the velocity or the mode, and ApplyToEngine writes both each frame from the streamed
    // pose. The locomotion blend then works natively, as on the local player.

    // Face the puppet toward the local player (the yaw from puppet to player, in the source actor's
    // convention).
    const float yaw = std::atan2(-fwd.Y, -fwd.X) * 57.29578f;

    // Seed the interpolation state to the placement, so the first ApplyToEngine reproduces the
    // spawn transform with no pop.
    curPos_ = loc;
    curYaw_ = yaw;
    curPitch_ = 0.f;
    curHeadYawDelta_ = 0.f;
    curSpeed_ = 0.f;
    bodyYaw_.Reset(yaw);       // presentation yaw starts at the spawn facing
    targetPos_ = loc;
    targetYaw_ = yaw;
    targetPitch_ = 0.f;
    targetHeadYawDelta_ = 0.f;
    window_.Close();
    hasPose_ = false;  // the first network pose SNAPS away from this fake placement
    // Push the placement to the engine now: the same transform SpawnActor placed, no visual pop.
    ApplyToEngine();
    dirty_ = false;     // just pushed it

    // A one-shot head-graph diagnostic at spawn (the AnimBP's LookAt and ModifyBone nodes).
    if (void* puppetMeshComp = Pup::GetSkeletalMeshComponent(actor_)) {
        Pup::DumpKerfurHeadGraph(puppetMeshComp);
    }

    UE_LOGI("RemotePlayer::Spawn: puppet=%p at (%.0f,%.0f,%.0f) yaw=%.0f nick='%s'",
            actor_, loc.X, loc.Y, loc.Z, yaw, ue_wrap::log::Name(nickname_).c_str());
    slot_ = peerSlot;
    return true;
}

bool RemotePlayer::valid() const {
    // IsLiveAt, not IsLive: the slot captured at Spawn rejects a GC-freed and recycled address
    // that IsLive's self-read would pass (a per-tick access violation and an RSS balloon once). The
    // null check short-circuits, so a stale index after Destroy is harmless.
    return actor_ != nullptr && R::IsLiveAt(actor_, internalIdx_);
}

void RemotePlayer::SetVitals(float health01, float food01, float sleep01) {
    // Edge-detect a health drop before overwriting health_ and arm the hurt flash; kHurtEpsilon is
    // over one wire quantisation step, so dequantisation jitter at a steady health never trips it,
    // and a fresh drop pushes the deadline out (rapid hits make one flash). Gated on hasPose_: the
    // first SetVitals runs before it is set, so a puppet spawning for an already damaged peer seeds
    // health_ without a flash.
    if (hasPose_ && health01 + kHurtEpsilon < health_) {
        hurtFlashEndMs_ = NowMs() + kHurtFlashMs;
        static bool sLoggedOnce = false;
        if (!sLoggedOnce) {
            sLoggedOnce = true;
            UE_LOGI("vitals: puppet took damage (health %.2f -> %.2f) -- hurt flash armed (first hit logged)",
                    health_, health01);
        }
    }
    health_ = health01;
    food_ = food01;
    sleep_ = sleep01;
}

void RemotePlayer::SetTargetPose(const coop::net::PoseSnapshot& snap) {
    if (!valid()) { actor_ = nullptr; return; }
    lastPoseMs_ = NowMs();

    // The vitals ride the pose packet and snap (the nameplate, the hit judge's alive test); before the
    // interpolation branches, so they apply on the first packet, a teleport snap and the normal
    // path.
    SetVitals(coop::net::DequantizeUnitFraction(snap.healthFrac),
              coop::net::DequantizeUnitFraction(snap.foodFrac),
              coop::net::DequantizeUnitFraction(snap.sleepFrac));

    // The ragdoll display, edge-detected off the streamed bit (PeerRagdoll owns the lifecycle);
    // an end re-bases the presentation yaw on the wire truth, since its Update was skipped during
    // the flop.
    if (ragdoll_.OnWireBit((snap.stateBits & coop::net::kStateBitRagdoll) != 0,
                           actor_, internalIdx_, slot_)) {
        bodyYaw_.Reset(curYaw_);
        NoteRagdollStopped();
    }

    ShowBurning((snap.stateBits & coop::net::kStateBitBurning) != 0);

    // The base this pose names, if this peer resolves one: the puppet rides it and every position below is an offset from it.
    UpdateBase(snap);
    const ue_wrap::FVector tgtPos = riding_ ? ue_wrap::FVector{snap.bx, snap.by, snap.bz}
                                            : ue_wrap::FVector{snap.x, snap.y, snap.z};

    // The first packet: the puppet sits at the placeholder placement, so snap rather than
    // interpolate across the whole vector.
    if (!hasPose_) {
        curPos_ = tgtPos;
        curYaw_ = snap.yaw;
        curPitch_ = snap.pitch;
        curHeadYawDelta_ = snap.headYawDelta;
        curSpeed_ = snap.speed;
        curStateBits_ = snap.stateBits;
        bodyYaw_.Reset(snap.yaw);  // presentation yaw snaps with the real pose
        targetPos_ = tgtPos;
        targetYaw_ = snap.yaw;
        targetPitch_ = snap.pitch;
        targetHeadYawDelta_ = snap.headYawDelta;
        window_.Close();  // freeze (no interp budget)
        hasPose_ = true;
        ApplyToEngine();
        dirty_ = false;  // just pushed it
        coop::puppet_events::AnnouncePlaced(slot_);
        return;
    }

    // Snap on a true teleport (a door warp, a respawn): the legal-motion budget is a base plus half
    // a second at the reported speed, which LAN jitter never reaches.
    const float dist = Dist3(curPos_, tgtPos);
    const float snapLimit = kSnapBaseCm + kSnapPerSpeedSec * std::fabs(snap.speed);
    if (dist > snapLimit) {
        UE_LOGI("RemotePlayer::SetTargetPose: SNAP (dist=%.0f > %.0f cm)", dist, snapLimit);
        curPos_ = tgtPos;
        curYaw_ = snap.yaw;
        curPitch_ = snap.pitch;
        curHeadYawDelta_ = snap.headYawDelta;
        curSpeed_ = snap.speed;
        curStateBits_ = snap.stateBits;
        bodyYaw_.Reset(snap.yaw);  // a teleport re-bases the presentation yaw too
        targetPos_ = tgtPos;
        targetYaw_ = snap.yaw;
        targetPitch_ = snap.pitch;
        targetHeadYawDelta_ = snap.headYawDelta;
        window_.Close();  // no active window
        ApplyToEngine();
        dirty_ = false;  // just pushed it
        return;
    }

    // Advance before rebasing (MTA's SetTargetPosition calls UpdateTargetPosition first): bring
    // curPos_ up to now with the still-open window's cached error before the target is overwritten.
    // Poses arriving every frame otherwise re-open the window at now, the same-frame Tick reads
    // alpha ~0, and the puppet trails a moving source by seconds.
    AdvanceInterp();

    // The normal path: a fresh window from cur to the new target, the error cached now, each Tick
    // applying dAlpha times the cached error, so the motion is linear (MTA's form, not a geometric
    // decay); a packet arriving before alpha 1 rebases from wherever cur got to.
    targetPos_ = tgtPos;
    targetYaw_ = snap.yaw;
    targetPitch_ = snap.pitch;
    targetHeadYawDelta_ = snap.headYawDelta;
    curSpeed_ = snap.speed;  // speed is not interpolated; AnimBP blends locomotion
    curStateBits_ = snap.stateBits;  // state flags snap immediately
    errorPos_.X = tgtPos.X - curPos_.X;
    errorPos_.Y = tgtPos.Y - curPos_.Y;
    errorPos_.Z = tgtPos.Z - curPos_.Z;
    errorYaw_ = OffsetDegrees(curYaw_, snap.yaw);
    // Pitch is a straight delta: the source clamps view pitch to about (-89, 89), so it never
    // crosses 180.
    errorPitch_ = snap.pitch - curPitch_;
    // headYawDelta is the camera lead in (-180, 180]; a fast spin can cross 180, so shortest-arc.
    errorHeadYawDelta_ = OffsetDegrees(curHeadYawDelta_, snap.headYawDelta);
    window_.Open(NowMs(), kInterpWindowMs);
    dirty_ = true;  // a new window is open; Tick will start applying motion this frame
}

void RemotePlayer::AdvanceInterp() {
    // LerpWindow owns the timing (alpha = clamp((now - start) / window), dAlpha per call); dAlpha
    // times the cached errors here, and at alpha 1 cur snaps to target. Runs every Tick and first
    // thing in SetTargetPose.
    if (!window_.IsOpen()) return;  // no window open -- frozen at target

    bool arrived = false;
    const float dAlpha = window_.Advance(NowMs(), &arrived);  // same alpha/dAlpha bookkeeping, shared

    curPos_.X         += errorPos_.X         * dAlpha;
    curPos_.Y         += errorPos_.Y         * dAlpha;
    curPos_.Z         += errorPos_.Z         * dAlpha;
    curYaw_           += errorYaw_           * dAlpha;
    curPitch_         += errorPitch_         * dAlpha;
    curHeadYawDelta_  += errorHeadYawDelta_  * dAlpha;
    dirty_ = true;  // pose moved -> needs an engine push (the caller does it)

    if (arrived) {  // window closed at alpha>=1
        curPos_ = targetPos_;  // exact arrival (kills any float drift over the window)
        curYaw_ = targetYaw_;
        curPitch_ = targetPitch_;
        curHeadYawDelta_ = targetHeadYawDelta_;
    }
}

void RemotePlayer::Tick() {
    if (!valid()) { actor_ = nullptr; return; }

    // No receiver-side Z calibration: the wire carries the source's actor Z and the puppet's is
    // pinned to it every ApplyToEngine; a crouch descends a few centimetres at the source and the
    // puppet follows.

    // Advance the open window to now (MTA's per-frame UpdateTargetPosition); the same helper opens
    // SetTargetPose.
    AdvanceInterp();

    // Advance the body-yaw presentation (the turn in place, coop/player/puppet_body_yaw.h), which
    // keeps moving while the wire is quiet, so it sets dirty_ itself. Skipped while ragdolled: the
    // pelvis attachment owns the transform.
    if (!ragdoll_.Active() &&
        bodyYaw_.Update(NowMs(), curSpeed_, curYaw_, curHeadYawDelta_)) {
        dirty_ = true;
    }
    // Skip the engine write when nothing changed since the last push: the puppet runs no physics
    // integration (its movement and actor ticks are parked), so a frozen pose stays where it is,
    // and re-writing the same transform dozens of times a second is wasted dispatch.
    if (dirty_) {
        ApplyToEngine();
        dirty_ = false;
    }

    // The hurt flash toggles on the edges of its window: a deadline, so the ~0.5 s is
    // FPS-independent, and exactly one repaint at the start and one at the end.
    const bool wantFlash = (hurtFlashEndMs_ != 0 && NowMs() < hurtFlashEndMs_);
    if (wantFlash != hurtFlashActive_) {
        hurtFlashActive_ = wantFlash;
        // The nameplate reads IsHurtFlashing() and flashes red; the body's own skin is tinted on the
        // rising edge and put back on the falling one. Under a body fall the Mesh is the fallen body
        // and shows the tint; under the plush the kel meshes are hidden, so only the nameplate flashes.
        // PROBE (hurt_flash_gc_probe): slot 0's material class before the flash, a collection forced inside
        // it, and the class after the restore -- a material the collection took shows as a changed class; a picture
        // it took does not (hurt_tint_drill compares the pictures).
        static const bool sHfg = coop::config::ResolveFlag(::coop::config_registry::rows::hurt_flash_gc_probe);
        auto hfgClasses = [this](const char* when) {
            void* a = E::PuppetBodyMaterial(actor_, false, 0);
            void* b = E::PuppetBodyMaterial(actor_, true, 0);
            UE_LOGI("[HFG] %s native=%ls visible=%ls", when, a ? R::ClassNameOf(a).c_str() : L"null",
                    b ? R::ClassNameOf(b).c_str() : L"null");
        };
        if (wantFlash) {
            if (sHfg) hfgClasses("before flash");
            E::ApplyHurtTint(actor_, hurtSavedMaterials_, coop::skin_effects::OutfitsOf(actor_));
            if (sHfg) UE_LOGI("[HFG] flash on, collection forced ran=%d", E::ForceGarbageCollection() ? 1 : 0);
        } else {
            E::RestoreHurtTint(hurtSavedMaterials_);
            if (sHfg) hfgClasses("after restore");
        }
        if (!wantFlash) hurtFlashEndMs_ = 0;
    }
}

void RemotePlayer::ShowBurning(bool burning) {
    // The wanted state is the owner's bit; the shown state changes only when the flame switch was
    // dispatched. A change is tried at once and then about once a second until it takes; a held ON is
    // re-asserted at the same cadence, which covers a body whose components were rebuilt.
    const auto now = std::chrono::steady_clock::now();
    const bool change = burning != burningShown_;
    if (!change && !(burning && now >= burningNextTry_)) return;
    if (change && burningTried_ && now < burningNextTry_) return;
    burningNextTry_ = now + std::chrono::seconds(1);
    if (!actor_ || !R::IsLiveAt(actor_, internalIdx_)) return;
    if (!ue_wrap::puppet::SetBurningFlame(actor_, burning)) {
        burningTried_ = true;
        if (!burningFailSaid_) {
            burningFailSaid_ = true;
            UE_LOGW("remote_player: puppet %p has no flame to switch %s (burningEffect did not resolve) -- "
                    "its owner's burning is not shown", actor_, burning ? "on" : "off");
        }
        return;
    }
    burningTried_ = false;
    if (change)
        UE_LOGI("remote_player: puppet %p flame %s (its owner's burning bit)", actor_, burning ? "on" : "off");
    burningShown_ = burning;
}

void RemotePlayer::ReleaseHurtFlash() {
    hurtFlashEndMs_ = 0;
    hurtFlashActive_ = false;
    E::DiscardHurtTint(hurtSavedMaterials_);
}

void RemotePlayer::Destroy() {
    ReleaseHurtFlash();  // first: a puppet whose body already went still holds the flash's pins
    // The plush display is a separate actor that would outlive the puppet as an orphan: torn down first, with its latches,
    // and also for a puppet whose body already went (a world change), so a respawn starts un-ragdolled.
    ragdoll_.TeardownForDestroy();
    lastPoseMs_ = 0;  // this object is used again for the slot's next player
    if (!actor_) return;
    ResetBurning();
    // The AnimInstance dies with the actor, so no field cleanup.
    // The skin effect rig's face actor is a separate world actor too.
    coop::skin_effects::OnBodyDestroyed(actor_);
    // IsLiveAt: if the puppet was GC-freed and its address recycled, plain IsLive would pass
    // and DestroyActor would destroy the foreign object at that address.
    if (R::IsLiveAt(actor_, internalIdx_)) E::DestroyActor(actor_);
    actor_ = nullptr;
    internalIdx_ = {};
    hasPose_ = false;
    ForgetBase();
    window_.Close();
    dirty_ = false;
    bodyYaw_.Reset(0.f);    // clears the latch + dt clock; re-seeded at the next Spawn
    appliedSkin_.clear();        // the next Spawn re-applies from skin_shown
    plateWorn_ = {};
    UE_LOGI("RemotePlayer::Destroy: puppet + nameplate gone");
}

bool RemotePlayer::ApplySkin(const std::string& skinName) {
    if (!valid()) return false;  // the shown name lives in skin_shown; the next Spawn reads it
    if (appliedSkin_ == skinName) return true;
    // End an active hurt flash before the swap: its saved materials belong to the old rig, and a tint
    // left on an instance a slot keeps would live on as the new skin's, which CreateDynamicMaterialInstance
    // hands back as it finds it.
    if (hurtFlashActive_) {
        E::RestoreHurtTint(hurtSavedMaterials_);
        hurtFlashActive_ = false;
        hurtFlashEndMs_ = 0;
    }
    // dr_kel needs the pristine baseline; a custom skin resolves its own mesh.
    void* nativeMesh = coop::local_body::NativeBodyMesh();
    if (!coop::client_model::ApplySkinToBody(actor_, skinName, nativeMesh)) return false;
    appliedSkin_ = skinName;
    plateWorn_ = coop::plate_lift::Measure(Pup::GetSkeletalMeshComponent(actor_), skinName);
    ragdoll_.OnSkinChanged(actor_);
    return true;
}

void RemotePlayer::NoteRagdollStopped() {
    if (!RagdollRestoreOff()) coop::puppet_seat::OnBodyChanged(slot_);  // the display's attachment is gone: a stored seat is applied
}

void RemotePlayer::OnSeatReleased() {
    bodyYaw_.Reset(curYaw_);
    dirty_ = true;
}

void RemotePlayer::ApplyToEngine() {
    // While a fall is shown the pose drive writes nothing: under the plush the puppet is pelvis-attached to
    // it (its own meshes hidden), so the engine syncs its transform and a SetActorLocation would fight the
    // attachment; under a body the follow places the puppet's actor. curPos_ keeps tracking the wire
    // meanwhile, so the first post-recover apply resumes from the owner's pose. StoppedNow means the
    // display died under us (a level-transition GC): re-base the yaw and fall through.
    switch (ragdoll_.DriveAttached(actor_, internalIdx_)) {
    case PeerRagdoll::Drive::Attached:
        return;
    case PeerRagdoll::Drive::StoppedNow:
        bodyYaw_.Reset(curYaw_);
        NoteRagdollStopped();
        break;
    case PeerRagdoll::Drive::Inactive:
        break;
    }

    // Seated, the body is attached to its ATV (coop/player/puppet_seat.h) and the engine carries it: no location, rotation,
    // movement drive or footstep is written. curPos_ keeps tracking the wire, so the first apply after the seat lets go
    // resumes from the owner's pose. The cone and the head look below still run.
    const bool seated = coop::puppet_seat::HoldsBody(slot_);
    float shownYaw = bodyYaw_.Yaw();
    if (seated) {
        // The cone's yaw is measured against the body's actual world yaw, which the ATV turns.
        ue_wrap::FRotator world{};
        if (E::TryGetActorRotation(actor_, world)) shownYaw = world.Yaw;
    } else {
        // The wire carries the source's actor Z (the capsule centre, MTA's vPos shape, unaffected by BP
        // init transients), and the puppet's actor is the wire pose unchanged: both ends are
        // mainPlayer_C, so no actor-level Z or yaw offset exists.
        // The yaw is bodyYaw_ (the presentation), not curYaw_ (the wire truth): standing, the body holds so the
        // head can lead.
        E::SetActorLocationAndRotation(actor_, WorldPosForWrite(), ue_wrap::FRotator{0.f, shownYaw, 0.f});
    }

    // The flashlight cone: drive the puppet's lag_fl spring arm pitch so the cone points where the
    // source looks. On a real player the actor's tick updates it from the camera; the puppet's
    // actor tick is off, so it would freeze at the spawn orientation and the cone would point at
    // the ground. Through K2_SetRelativeRotation by reflection, the canonical transform
    // propagation; the function resolves once.
    if (auto* mp = reinterpret_cast<uint8_t*>(actor_)) {
        if (void* lag_fl = *reinterpret_cast<void**>(mp + P::off::AmainPlayer_lag_fl)) {
            if (R::IsLive(lag_fl)) {
                static void* sSetRelRotFn = nullptr;
                if (!sSetRelRotFn) {
                    if (void* sc = R::FindClass(P::name::SceneComponentClass)) {
                        sSetRelRotFn = R::FindFunction(sc, P::name::SetRelativeRotationFn);
                    }
                }
                // The relative yaw compensates the body-yaw hold: the cone must point at the camera
                // (curYaw_ + curHeadYawDelta_) while the parent shows bodyYaw_, so the difference
                // is shortest-arced.
                const float flRelYaw = OffsetDegrees(
                    shownYaw, curYaw_ + curHeadYawDelta_);
                if (sSetRelRotFn) {
                    ue_wrap::FRotator rot{curPitch_, flRelYaw, 0.f};
                    ue_wrap::ParamFrame f(sSetRelRotFn);
                    f.Set<ue_wrap::FRotator>(L"NewRotation", rot);
                    f.Set<bool>(L"bSweep", false);
                    f.Set<bool>(L"bTeleport", true);
                    ue_wrap::Call(lag_fl, f);
                } else {
                    // Fallback: a direct write; if the function does not resolve the engine would
                    // not propagate either way. FRotator is {Pitch, Yaw, Roll}.
                    auto* rr = reinterpret_cast<float*>(
                        reinterpret_cast<uint8_t*>(lag_fl) +
                        P::off::USceneComponent_RelativeRotation);
                    rr[0] = curPitch_;
                    rr[1] = flRelYaw;
                }
            }
        }
    }

    // Drive the puppet's own CharacterMovement so the AnimBP's update reads the velocity
    // it reads on the local player (spd); its tick is parked, so these fields
    // are ours. The source streams its actor yaw and a speed magnitude, so the planar velocity is
    // rebuilt along the body forward; the mode mirrors the in-air bit (MOVE_Falling or
    // MOVE_Walking), which the AnimBP does not read. Through ue_wrap::puppet, so the
    // CMC offsets stay in the wrapper. Not while seated: the attach is the pose.
    if (!seated) {
        const float yawRad = curYaw_ * 0.01745329252f;  // PI/180
        const ue_wrap::FVector vel{
            std::cos(yawRad) * curSpeed_,
            std::sin(yawRad) * curSpeed_,
            0.f,
        };
        const bool inAir = (curStateBits_ & coop::net::kStateBitInAir) != 0;
        Pup::DriveCharacterMovement(actor_, vel, inAir);
        // Run-loudness parity: lib_C::step's volume reads MaxWalkSpeed, which the parked puppet
        // never updates, so the native sprint knob is mirrored from the streamed speed at the
        // stride emitter's run boundary.
        Pup::DriveSprintWalkSpeed(
            actor_, curSpeed_ > coop::puppet_footsteps::Stride::kRunSpeedCmS);
        // Footstep audio: the native accumulator lives in the puppet's suppressed BP tick, so the
        // coop layer strides the interpolated displacement and dispatches the game's own
        // lib_C::step (coop/player/puppet_footsteps.h). One StepDue verdict drives both the native
        // step and the skin step effects (two accumulators drift apart into doubled steps). The
        // default step's volume is the skin layer's call: a replace-mode variant mutes it to 0, and
        // lib step still runs its trace, water and friction side effects.
        const bool crouched = (curStateBits_ & coop::net::kStateBitCrouched) != 0;
        const ue_wrap::FVector stepAt = WorldPos();
        if (footsteps_.StepDue(curPos_, curSpeed_, !inAir, crouched)) {
            // A step whose ground trace finds nothing is silent. The trace's hit is read back and said only under
            // step_ground_log: the first step, every 25th and every 25th miss, a line no normal run carries.
            static const bool sayGround = coop::config::ResolveFlag(coop::config_registry::rows::step_ground_log);
            bool ground = false;
            ue_wrap::votv_lib::CharacterStep(
                actor_, coop::skin_effects::DefaultStepVolume(
                            actor_, coop::puppet_footsteps::Stride::kStepVolume), sayGround ? &ground : nullptr);
            const bool sayStep = (stepsPlayed_++ % 25) == 0;
            if (sayGround && ((!ground && (stepMisses_++ % 25) == 0) || sayStep))
                UE_LOGI("puppet_footsteps: slot %u stepped at (%.0f,%.0f,%.0f), ground %s (%u steps, %u silent)",
                        static_cast<unsigned>(slot_), stepAt.X, stepAt.Y, stepAt.Z, ground ? "hit" : "missed",
                        stepsPlayed_, stepMisses_);
            coop::skin_effects::OnStep(actor_, stepAt);
        }
    }

    // The head look shows where the remote player is looking: a world look point rebuilt from the
    // streamed view (the wire yaw plus the camera lead, and the pitch), laid from the puppet's head
    // bone, through the kerfur AnimBP's native lookAt path. The target is camera truth while the
    // body shows bodyYaw_'s hold, so the body-relative clamps let the head lead until the body
    // catches up. The lead is synthesised here: the source's first-person body follows the camera
    // at once, so it never emerges from the wire.
    {
        constexpr float kDeg2Rad = 0.01745329252f;
        const float yawRad   = (curYaw_ + curHeadYawDelta_) * kDeg2Rad;
        const float pitchRad = curPitch_ * kDeg2Rad;
        const float cp = std::cos(pitchRad);
        ue_wrap::FVector head{};   // the head bone: the name plate's anchor sits above it
        if (!TryReadHeadBone(head)) return;   // no bone this tick: the head keeps its last look
        constexpr float kLookDist = 10000.f;  // LookAt uses the direction; far, so a bone's sway barely turns it
        const ue_wrap::FVector worldLook{
            head.X + cp * std::cos(yawRad) * kLookDist,
            head.Y + cp * std::sin(yawRad) * kLookDist,
            // Up is positive.
            head.Z + std::sin(pitchRad) * kLookDist,
        };
        Pup::DriveHeadLookAtWorld(actor_, worldLook);
        // The head probe (ini puppet_head_probe=1, ~1 Hz, otherwise a no-op): the desired head
        // twist against the rendered head bone's and the native clamp.
        coop::puppet_head_probe::Tick(actor_, bodyYaw_.Yaw(),
                                      curYaw_ + curHeadYawDelta_, curPitch_);
    }
}

bool RemotePlayer::SetLocation(const ue_wrap::FVector& location) {
    if (!valid()) { actor_ = nullptr; return false; }  // valid() = IsLive (not just non-null)
    return E::SetActorLocation(actor_, location);
}

bool RemotePlayer::TryGetLocation(ue_wrap::FVector& out) const {
    out = {};
    if (!valid()) return false;  // never read a dying actor (PendingKill on level change)
    return E::TryGetActorLocation(actor_, out);
}

// The same convention as the head look: yaw = the wire yaw + the head-yaw delta, pitch = the controller pitch; the unit
// forward is (cp cos y, cp sin y, sin p).
namespace {
ue_wrap::FVector AimForward(float yaw, float headYawDelta, float pitch) {
    constexpr float kDeg2Rad = 0.01745329252f;
    const float yawRad   = (yaw + headYawDelta) * kDeg2Rad;
    const float pitchRad = pitch * kDeg2Rad;
    const float cp = std::cos(pitchRad);
    return { cp * std::cos(yawRad), cp * std::sin(yawRad), std::sin(pitchRad) };
}
}  // namespace

ue_wrap::FVector RemotePlayer::GetSyncedAimDirection() const {
    return AimForward(curYaw_, curHeadYawDelta_, curPitch_);
}

ue_wrap::FVector RemotePlayer::GetLatestAimDirection() const {
    return AimForward(targetYaw_, targetHeadYawDelta_, targetPitch_);
}

bool RemotePlayer::TryGetEyePosition(ue_wrap::FVector& out) const {
    out = {};
    if (!valid()) return false;
    // The puppet's own camera component first: the point its game traces from. A component whose world location did not
    // read answers the exact origin, which no camera is at.
    ue_wrap::FVector cam{};
    if (E::ReadMainPlayerCameraLocation(actor_, cam) && !(cam.X == 0.f && cam.Y == 0.f && cam.Z == 0.f) &&
        std::isfinite(cam.X) && std::isfinite(cam.Y) && std::isfinite(cam.Z)) {
        out = cam;
        // The puppet's own body never crouches, so its camera stands at the upright height over a centre that has sunk.
        if (Crouched()) out.Z -= kCrouchedEyeDropCm;
        return true;
    }
    // Else the head bone as it is: no nameplate lift, no filter -- a point the sender's eye can be measured against.
    ue_wrap::FVector bone{};
    if (!TryReadHeadBone(bone) || !std::isfinite(bone.X) || !std::isfinite(bone.Y) || !std::isfinite(bone.Z)) return false;
    out = bone;
    return true;
}

bool RemotePlayer::TryGetHeadPosition(ue_wrap::FVector& out) const {
    const auto finite = [](const ue_wrap::FVector& v) { return std::isfinite(v.X) && std::isfinite(v.Y) && std::isfinite(v.Z); };
    if (TryReadHeadBone(out) && finite(out)) return true;
    if (!TryGetLocation(out) || !finite(out)) return false;
    out.Z += 65.f;   // the capsule's centre to a standing head
    return true;
}

bool RemotePlayer::TryGetHeadAnchor(ue_wrap::FVector& out) const {
    out = {};
    if (!valid()) return false;
    // The anchor is the head bone (TryReadHeadBone; a bone-less mesh anchors at the component transform), lifted above
    // the skull. The per-frame anim jitter is smoothed below.
    ue_wrap::FVector raw{};
    const bool haveBone = TryReadHeadBone(raw);
    if (haveBone) {
        raw.Z += coop::plate_lift::kBaseCm;
    } else {
        // The transient fallback (a dying component, the pre-first-anim tick): the actor pivot. With
        // neither readable there is no anchor.
        if (!TryGetLocation(raw)) return false;
        raw.Z += 30.f;
    }
    // Smoothing: X and Y pass through raw (the plate must track walking with zero lag), and only Z,
    // where the jitter lives (head bob, crouch blends, the flop), runs through a ~70 ms low-pass.
    // dt is real elapsed time, so several same-tick callers advance the filter once; a
    // teleport-sized jump or the first sample snaps.
    const uint64_t now = NowMs();
    const float dz = raw.Z - headAnchorZ_;
    constexpr float kSnapZCm = 200.f;
    // The snap test routes NaN: a NaN bone read must fall into the snap branch (healed the tick the
    // raw turns finite), not the advance branch, which would poison the anchor forever, since NaN
    // fails every comparison.
    if (headAnchorAtMs_ == 0 || !(dz >= -kSnapZCm && dz <= kSnapZCm)) {
        headAnchorZ_ = raw.Z;
    } else if (now > headAnchorAtMs_) {
        const float dtMs = static_cast<float>(now - headAnchorAtMs_);
        headAnchorZ_ += dz * (1.f - std::exp(-dtMs / 70.f));
    }
    headAnchorAtMs_ = now;
    out = {raw.X, raw.Y, headAnchorZ_};
    return true;
}

bool RemotePlayer::TryGetPlateAnchor(ue_wrap::FVector& out, ue_wrap::FVector* headPoint) const {
    if (!TryGetHeadAnchor(out)) return false;
    if (headPoint) *headPoint = out;
    out.Z += coop::plate_lift::LiftCm(plateWorn_) - coop::plate_lift::kBaseCm;
    return true;
}

void RemotePlayer::SetNickname(std::wstring name) { nickname_ = std::move(name); }

}  // namespace coop

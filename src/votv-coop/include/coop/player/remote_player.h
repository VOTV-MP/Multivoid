// coop/player/remote_player.h -- the network-driven remote player. RemotePlayer owns the network
// state (the streamed pose, the interpolation, the vitals) and a pointer to the engine actor it
// renders through: a mainPlayer_C orphan spawned inert, its per-screen systems stripped, its
// GameMode pointer nulled and its actor and movement ticks disabled. The puppet's AnimBP reads
// its own movement component's Velocity for locomotion, and ApplyToEngine writes that field
// (and MovementMode, which the AnimBP does not read) each frame from the streamed pose, as the
// local player's possessed component does. Engine memory is reached only through ue_wrap.

#pragma once

#include <chrono>

#include "coop/element/lerp_window.h"
#include "coop/net/protocol.h"
#include "coop/player/puppet_body_yaw.h"
#include "coop/player/players_registry.h"  // kPeerIdUnknown
#include "coop/player/puppet_footsteps.h"
#include "coop/player/peer_ragdoll.h"
#include "coop/player/plate_lift.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop {

class RemotePlayer {
public:
    // Spawn the puppet in the live world, placed by the local player. Needs gameplay loaded and the game thread; sets actor()
    // on success. `skinName` is the body skin this peer announced: empty, "dr_kel" or an unresolvable pak gives the pristine
    // kel baseline (local_body::NativeBodyMesh, not the local pawn's live mesh, which may itself be skin-swapped). A custom
    // skin rides the same skeleton, so the local AnimClass drives it. A skin that lands after spawn is applied live by
    // ApplySkin. `peerSlot` is the peer this puppet is, or kPeerIdUnknown for a puppet no session owns (the boot-time dev
    // scenarios): a slot registers the puppet in players::Registry from inside the spawn, before its BeginPlay, so it answers
    // IsPuppet from its first overlap; the caller unregisters it after Destroy. A slot out of range, or this machine's own
    // slot, returns false before spawning. A failed spawn leaves actor() null; the slot's puppet pointer is cleared when the
    // callback had registered it, and untouched when the spawn failed before the callback ran.
    bool Spawn(const std::string& skinName = std::string(),
               uint8_t peerSlot = players::kPeerIdUnknown);

    // Re-skin a live puppet (a mid-session SkinChange, or a Join that raced the first pose). A
    // no-op without a puppet (the next Spawn reads skin_shown) or with the name already applied.
    // True when the body wears the name. Game thread only.
    bool ApplySkin(const std::string& skinName);

    bool valid() const;

    // Whether a network pose has placed the puppet. Before the first it stands at its spawn
    // placeholder, in front of the local player, which says nothing of where the peer is.
    bool HasPose() const { return hasPose_; }
    bool Crouched() const { return (curStateBits_ & coop::net::kStateBitCrouched) != 0; }  // by the last pose applied
    bool Away() const { return (curStateBits_ & coop::net::kStateBitAway) != 0; }  // by the last pose applied

    // Receiver-side interpolation, two calls on the game thread. SetTargetPose on each new pose from the wire: computes the
    // error from the current applied pose and opens a kInterpWindowMs window to walk toward it, or snaps when the error
    // exceeds the snap threshold (a teleport) or on the first packet (the spawn placement is a placeholder). Tick every
    // game-thread tick: advances the interpolation (dAlpha times the cached error per frame, frozen at alpha 1 until the next
    // packet) and applies the pose to the engine. Speed is not interpolated; the AnimBP's locomotion blend smooths it.
    void SetTargetPose(const coop::net::PoseSnapshot& snap);

    void Tick();

    // Ragdoll physics sync, on each fresh RagdollPose packet while the peer ragdolls: the first one after the
    // wire bit's edge completes the display's rise, later ones drive it (the plush's pelvis velocity, or the
    // body's follow of the streamed pelvis). A no-op until a rise is pending or shown. Game thread only.
    void SetRagdollPose(const coop::net::RagdollPoseSnapshot& snap);

    // Tear down the puppet (DestroyActor on the engine actor) and its nameplate. Called on peer
    // disconnect; the next remote pose re-spawns a fresh puppet through the pump's auto-spawn path.
    void Destroy();
    // Ends a hurt flash without a restore, its render targets and pins released. Destroy runs it, and the drive runs
    // it for a slot whose puppet is no longer valid, so a body gone mid-flash keeps nothing of the flash rooted.
    void ReleaseHurtFlash();

    // An absolute position only (a teleport, no sweep), for the harness; the network path is SetTargetPose and Tick.
    bool SetLocation(const ue_wrap::FVector& location);

    // The engine-reported location; false when the puppet is not valid or the read failed.
    bool TryGetLocation(ue_wrap::FVector& out) const;

    // Where the pose stream has put the puppet (the interpolated pose, a base's offset resolved), read from this object and
    // not asked of the engine: no dispatch. False before the first pose, when it stands at its spawn placeholder. For a test
    // that only needs the place to within the interpolation's trail (a near list). Game thread.
    bool TryGetStreamedLocation(ue_wrap::FVector& out) const {
        out = hasPose_ ? WorldPos() : ue_wrap::FVector{};
        return hasPose_;
    }

    uint64_t LastPoseMs() const { return lastPoseMs_; }  // the newest streamed pose, steady-clock ms; 0 = never

    // The point above the head where the voice speaker stands, whatever skin is worn: the head bone of the mesh the peer
    // is rendered by (the ragdoll body while ragdolled, the skin mesh otherwise), lifted above the skull, its height
    // low-pass filtered (about 70 ms; teleports snap). False when the puppet or both bone and pivot cannot be read.
    bool TryGetSpeakerAnchor(ue_wrap::FVector& out) const;

    // The world point the nameplate anchors to: the speaker's point, raised by what the worn skin's head takes over Dr.
    // Kel's (coop/player/plate_lift). `headPoint`, where asked, takes the speaker's point of the same bone read.
    bool TryGetPlateAnchor(ue_wrap::FVector& out, ue_wrap::FVector* headPoint = nullptr) const;

    // The voice's place: the head bone as it is, else the pivot raised to a standing head. False when neither reads.
    bool TryGetHeadPosition(ue_wrap::FVector& out) const;

    // The point this peer looks from, for a judge of a claim and the mirror of what they hold: the puppet's camera,
    // lowered while they crouch, else its head bone as it is (no lift, no filter). False when the puppet is not valid
    // or neither reads finite. Game thread.
    bool TryGetEyePosition(ue_wrap::FVector& out) const;

    // The unit forward vector of the puppet's synced aim (curYaw_ plus curHeadYawDelta_, curPitch_), the convention
    // DriveHeadLookAtWorld uses, so it points where the puppet looks. Positions a puppet-held item at the hand, since the
    // puppet's own tick does not drive it. Game thread.
    ue_wrap::FVector GetSyncedAimDirection() const;
    // The same unit forward vector from the NEWEST streamed pose (the target the interpolation is heading to: the last
    // packet's yaw, headYawDelta and pitch), not the interpolated one, which trails it by the interpolation window.
    // What a judge of a swing reads: the sender's aim as the stream last said it. Game thread.
    ue_wrap::FVector GetLatestAimDirection() const;
    // The same aim as a rotator (pitch, yaw, no roll), for a caller that wants the angles.
    ue_wrap::FRotator GetSyncedAimRotation() const { return {curPitch_, curYaw_ + curHeadYawDelta_, 0.f}; }

    // The raw engine puppet actor, nullptr before Spawn. Game thread only.
    void* GetActor() const { return actor_; }

    // The nickname rendered above the body, from the handshake; "..." until the peer's Join lands.
    void SetNickname(std::wstring name);
    const std::wstring& GetNickname() const { return nickname_; }

    // The streamed vitals, each a [0,1] fraction from every PoseSnapshot (health over maxHealth;
    // food and sleep over kVitalScalarMax). Set from SetTargetPose; the nameplate reads all three for its
    // health, hunger and sleep, and the host's hit judge refuses a swing when health is 0. They never touch a
    // saveSlot, since a puppet write would corrupt the local player's persisted health. SetVitals
    // also edge-detects a health decrease and arms the hurt flash. Game thread only.
    void SetVitals(float health01, float food01, float sleep01);
    float GetHealth() const { return health_; }
    float GetFood() const { return food_; }
    float GetSleep() const { return sleep_; }
    // True while the hurt-flash window is active (a test seam).
    bool IsHurtFlashing() const { return hurtFlashActive_; }

    // True from the wire bit's edge while the peer's fall is displayed or its rise is pending; false after a failed rise.
    bool IsRagdollDisplayed() const { return ragdoll_.Active(); }
    // The simulating skeletal mesh that renders the fallen peer (the puppet's `Mesh`, or the plush's mesh); null unless
    // the display is shown. Slot-validated, so a test may deref it at once.
    void* FlopComponent() const { return ragdoll_.FlopComponent(); }
    // The puppet's own `Mesh` while a body fall is shown (the voice speaker attaches to it), else null.
    void* OwnFallenMesh() const { return ragdoll_.OwnMesh(); }
    void* PlushActor() const { return ragdoll_.PlushActor(); }
    PeerRagdoll::Streamed LastStreamed() const { return ragdoll_.LastStreamed(); }
    PeerRagdoll::RisePlacement RisePlaced() const { return ragdoll_.RisePlaced(); }
    void SayRagdollFollowEnd() { ragdoll_.SayFollowEnd(); }
    const std::string& AppliedSkin() const { return appliedSkin_; }
    // True if `actor` is this puppet's actor (a pointer compare) or its displayed fall: the `Mesh` under a body, the
    // live plush actor under the plush. False for null.
    bool OwnsBody(void* actor) const;

    void* actor() const { return actor_; }

    // The stride's lib_C::step calls so far, for a drill that counts a player's steps (coop/dev/vent_probe).
    uint32_t StepsPlayed() const { return stepsPlayed_; }

    // The body's seat on an ATV ended (coop/player/puppet_seat): the presentation yaw is re-based on the wire's and the
    // stream places the body again at the next apply. Game thread.
    void OnSeatReleased();

private:
    // Spawn's before-finish callback (engine::SpawnActor): keeps the deferred actor and registers it
    // under pendingSlot_, so the registry knows the body before its BeginPlay runs.
    static void OnBeforeFinish(void* ctx, void* actor);

    // The head bone of the rendered mesh, as the engine reports it: the two head accessors and the head look use it.
    bool TryReadHeadBone(ue_wrap::FVector& out) const;

    // The owner's burning bit onto this puppet's flame; SetTargetPose is its one caller, so the flame
    // follows the bit and nothing else.
    void ShowBurning(bool burning);
    void ResetBurning() {
        burningShown_ = false;
        burningTried_ = false;
        burningFailSaid_ = false;
        burningNextTry_ = {};
    }
    // Apply curPos_, curYaw_ and curSpeed_ to the engine actor and the AnimBP. Called by Tick once
    // per frame whether or not interpolation is active, so nothing that moved the actor between
    // frames leaves drift.
    void ApplyToEngine();

    // Advance the open interpolation window to now (the cur* state gains dAlpha times the cached
    // error); a no-op with no window open. Sets dirty_ and does not push to the engine. Called
    // every frame from Tick and as the first step of SetTargetPose: poses arrive about every frame,
    // and without the pre-advance each packet would re-open the window right before Tick read an
    // alpha near zero, so the puppet would trail a moving source by seconds. The motion already due
    // is applied first, then the error is rebased from the up-to-date position.
    void AdvanceInterp();

    // The interpolation window, about 4.5 send intervals at 60 Hz, so four consecutive late or
    // dropped poses stall the puppet briefly rather than snap it. With poses arriving every frame
    // the window never completes, and the steady-state trail is speed times window: about 9 cm at
    // a walk, 45 cm at a sprint. The window is the lag knob; shrinking it cuts the trail linearly
    // at the cost of jitter tolerance.
    static constexpr int kInterpWindowMs = 75;
    // Snap thresholds (cm): one window's legal motion at a sprint is about 30 cm, so anything past
    // base plus half a second of speed is a real teleport and is snapped rather than walked.
    static constexpr float kSnapBaseCm = 1000.f;
    static constexpr float kSnapPerSpeedSec = 0.5f;

    void* actor_ = nullptr;  // the engine puppet actor, a mainPlayer_C orphan; owned by the engine

    // The mover this puppet rides while its pose names one (coop/player/pose_bases): the puppet's root is attached to the mover's
    // platform actor (KeepWorld), so the engine carries it with the platform in the same update, and curPos_, targetPos_ and
    // errorPos_ are then OFFSETS from the platform's current location, not world positions. Set and cleared only by ChangeBase
    // (remote_player_based.cpp), which re-expresses the puppet's real place in the new space so nothing jumps. Never held
    // across a tick as a bare pointer: base_ is a CachedObjRef.
    struct BaseClaim {
        void* actor = nullptr;        // the platform actor, null for no base
        uint32_t id = 0;
        ue_wrap::FVector origin{};    // its location at the claim
    };
    ue_wrap::CachedObjRef base_;
    bool riding_ = false;
    uint32_t baseId_ = 0;
    ue_wrap::FVector baseOrigin_{};   // the platform's location at the last write, for leaving a base that died
    // A base this puppet did not take (the attach was refused) or lost (another attachment replaced it): its claim is treated as
    // none, so the absolute pose places the puppet, until the pose names another base or none.
    ue_wrap::CachedObjRef refusedBase_;
    // Judges the base `snap` names and rides it or leaves it (one attach attempt per change of base).
    void UpdateBase(const coop::net::PoseSnapshot& snap);
    // Tells the seat owner this puppet's ragdoll display stopped (the end, the display lost under it, a failed rise): a
    // stored seat is applied. The riders drill's red `ragdoll_restore_off` makes it say nothing.
    void NoteRagdollStopped();
    // The base `snap` names that this puppet may ride now: none for a pose naming none or one this peer does not resolve, one
    // refused, and while the body is ragdolled or seated (those attachments own its transform).
    BaseClaim ClaimOf(const coop::net::PoseSnapshot& snap);
    // Rides `to` (an empty claim: the world), re-expressing the puppet's real place in the new space; closes the window.
    void ChangeBase(const BaseClaim& to);
    // The world position curPos_ stands for, and the one an engine write takes (a base that died is left here).
    ue_wrap::FVector WorldPos() const;
    ue_wrap::FVector WorldPosForWrite();
    // The body is gone, or its base is: no base is ridden and none is refused.
    void ForgetBase() {
        riding_ = false;
        base_.Reset();
        baseId_ = 0;
        refusedBase_.Reset();
    }

    // The peer slot Spawn registers the puppet under, read by OnBeforeFinish during the spawn call.
    uint8_t pendingSlot_ = players::kPeerIdUnknown;

    // The peer slot this body is, set at the end of a successful Spawn; kPeerIdUnknown for a puppet no session owns.
    // The ragdoll stops and the pose guard name the seat owner's slot by it.
    uint8_t slot_ = players::kPeerIdUnknown;
    uint32_t stepsPlayed_ = 0, stepMisses_ = 0;   // the stride's lib_C::step calls; those that found no ground (counted under step_ground_log)

    // The GUObjectArray InternalIndex of actor_, captured in Spawn's before-finish callback while the
    // puppet was known live; valid() checks IsLiveByIndex, never plain IsLive. A mass GC purge can free the puppet without
    // our Destroy path running and recycle its slot to a smaller object; plain IsLive reads the
    // index from the object's own memory and passes on that impostor, and ApplyToEngine then
    // dereferences it at mainPlayer_C offsets. -1 means no puppet.
    int32_t internalIdx_ = -1;

    // The puppet actor sits at the wire pose with no offset, both ends being mainPlayer_C with identical settled
    // component chains; Spawn logs the live chain as a drift diagnostic only.
    // The head anchor for the nameplate and voice: the head bone of the rendered mesh. X and Y are
    // raw; only the height runs through the low-pass (head bob, crouch blends, the flop), and
    // teleports snap. Mutable, since the filter advances inside a const getter, keyed to real
    // elapsed time so multiple callers per tick are idempotent.
    mutable float    headAnchorZ_ = 0.f;
    mutable uint64_t headAnchorAtMs_ = 0;
    // The placeholder until the peer's Join lands; the nameplate repaints when SetNickname changes
    // it.
    std::wstring nickname_ = L"...";
    // The skin applied to actor_ (ApplySkin no-ops on a repeat; reset with the actor in Destroy).
    // Empty is the native kel.
    std::string appliedSkin_;
    coop::plate_lift::Worn plateWorn_{};   // what that skin measures for the plate's lift, read when it goes on
    // The streamed vitals fractions, full by default so a fresh puppet shows a full bar until the
    // first pose.
    float health_ = 1.f;
    float food_ = 1.f;
    float sleep_ = 1.f;
    // The hurt flash: a deadline in ms rather than a frame count, so its length is FPS-independent.
    // Armed on a detected health drop in SetVitals (the latest hit wins); Tick toggles the
    // nameplate colour and the body tint on the edge of the deadline, one repaint per
    // transition. Both reset in Destroy.
    uint64_t hurtFlashEndMs_ = 0;
    bool     hurtFlashActive_ = false;
    static constexpr uint64_t kHurtFlashMs = 500;     // red for about half a second per hit
    static constexpr float    kHurtEpsilon = 0.006f;  // over one wire quantisation step (1/255), so dequantisation jitter is ignored
    // What the hurt tint changed on both visible meshes, saved on the flash's rising edge and put
    // back on the falling one, with its render targets (ue_wrap/core/types.h SavedMaterial).
    std::vector<ue_wrap::SavedMaterial> hurtSavedMaterials_;

    // The interpolation state, game thread only. cur* is what was last applied to the engine,
    // target* what it walks toward.
    ue_wrap::FVector curPos_{};
    float            curYaw_ = 0.f;       // the source's actor yaw (body facing)
    float            curPitch_ = 0.f;     // the source's controller pitch (drives the head bone)
    float            curHeadYawDelta_ = 0.f;  // controller yaw minus actor yaw: the head's lead over the body
    float            curSpeed_ = 0.f;
    // The presentation body yaw (turn-in-place synthesis), what SetActorRotation shows; curYaw_
    // stays the wire truth. Reset on spawn, the first packet, a snap and a ragdoll recover;
    // advanced each Tick. See coop/player/puppet_body_yaw.h.
    coop::puppet_body_yaw::State bodyYaw_{};
    // The footstep stride emitter: walks the interpolated displacement and dispatches the game's
    // own step every native stride, since the puppet's BP tick (where the game's accumulator lives)
    // is suppressed.
    coop::puppet_footsteps::Stride footsteps_{};
    // The state bits (in air, ragdolled, burning), snapped on every SetTargetPose, never
    // interpolated. ApplyToEngine drives the movement mode from bit 0: set is falling, clear is
    // walking; the AnimBP reads no MovementMode (its foot IK lives in normalState's cached pose).
    uint8_t          curStateBits_ = 0;
    // The ragdoll display. Its whole lifecycle (the wire-bit edge arming a rise, the first pose
    // packet completing it as the puppet's own body or the plush, the pose stream, the drive, the
    // teardown) lives in coop/player/peer_ragdoll.h; the glue here keys off its returns
    // (a stop resets bodyYaw_, an applied pose sets dirty_). Torn down in Destroy.
    PeerRagdoll      ragdoll_;
    // The flame shown on this puppet, from the owner's burning bit: only the body's burningEffect
    // component, switched on and off; never ignite, its damage loop, its 2D pain sound or its camera
    // turn, which are the owner's. Re-asserted while the bit holds, so a respawned body shows it again.
    bool             burningShown_ = false;
    bool             burningTried_ = false;   // the last switch did not dispatch; retried each second
    bool             burningFailSaid_ = false;   // the missing flame was said, once per body
    std::chrono::steady_clock::time_point burningNextTry_{};
    ue_wrap::FVector targetPos_{};
    float            targetYaw_ = 0.f;
    float            targetPitch_ = 0.f;
    float            targetHeadYawDelta_ = 0.f;
    // Cached at SetTargetPose as target minus cur. The interpolation applies dAlpha times this each
    // frame; recomputing target minus cur per frame would decay geometrically, not linearly.
    ue_wrap::FVector errorPos_{};
    float            errorYaw_ = 0.f;
    float            errorPitch_ = 0.f;
    float            errorHeadYawDelta_ = 0.f;
    // The window timing lives in the shared coop::LerpWindow (element::Npc owns one too).
    // AdvanceInterp applies its dAlpha to the errors above; SetTargetPose opens it and closes it on
    // a snap.
    coop::LerpWindow window_;
    bool             hasPose_ = false;  // first packet snaps; spawn placeholder is fake
    uint64_t         lastPoseMs_ = 0;   // LastPoseMs
    bool             dirty_ = true;     // true while there's an unapplied change to push to the engine
};

}  // namespace coop

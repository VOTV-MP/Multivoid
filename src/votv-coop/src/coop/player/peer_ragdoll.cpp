// coop/player/peer_ragdoll.cpp -- see coop/player/peer_ragdoll.h. The plush display, the rise and the end of both displays,
// and the body's steps. The body's per-packet follow is peer_ragdoll_follow.cpp.
//
// Divergence from Source, one line: its ragdolls are capped (ragdoll_shared.cpp:711 g_ragdoll_maxcount, FCVAR_REPLICATED);
// a fallen peer is a player who gets up again, a dead one at its revive, so every one is shown and the
// frame-cost bound is owed (the build sheet's section 5).
//
// Divergence from Source, second line: a server ragdoll streams its 24 element positions and angles and the client blends
// back to the animation (physics_prop_ragdoll.cpp:59-65); this streams the pelvis alone and snaps to the standing pose at the
// end.

#include "coop/player/peer_ragdoll.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/peer_ragdoll_asset.h"
#include "coop/player/puppet_events.h"
#include "coop/player/puppet_seat.h"
#include "coop/player/skin_effects.h"

#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_skel_physics.h"
#include "ue_wrap/engine/world_identity.h"

#include <chrono>
#include <cmath>
#include <cstdio>

namespace coop {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace Pup = ue_wrap::puppet;
using ue_wrap::FRotator;
using ue_wrap::FVector;

namespace {

constexpr uint64_t kRiseTimeoutMs = 2000;  // a rise whose first pose packet has not come by then is given up
constexpr float kPlaceCm = 20.f;           // a late join's Mesh pelvis farther than this from the streamed one in XY is placed over it
constexpr float kLiveMoveXyCm = 150.f;     // a live rise's Mesh is moved in XY only when its pelvis lies farther than this
constexpr uint8_t kCollisionNone = 0;
constexpr uint8_t kCollisionQueryAndPhysics = 3;
constexpr int kAllChannels = 32;  // ECollisionChannel values
constexpr uint8_t kChannelWorldStatic = 0;
constexpr uint8_t kChannelWorldDynamic = 1;
constexpr uint8_t kChannelPawn = 2;  // ECC_Pawn (CXXHeaderDump/Engine_enums.hpp: ECC_WorldStatic 0, ECC_WorldDynamic 1, ECC_Pawn 2)
constexpr uint8_t kChannelPhysicsBody = 5;  // ECC_PhysicsBody (Engine_enums.hpp:655; 3 is Visibility and 4 Camera)

// What a fallen body answers on each of the 32 channels, one digit a channel (0 ignore 1 overlap 2 block): WorldStatic and
// WorldDynamic block, every other channel is ignored, Pawn included, so the body pushes nobody by contact and never meets its
// own puppet's capsule. Rig run rv12 measured this response set on a Pawn-typed Mesh (18 of 18 rises settled clean); the set
// together with the PhysicsBody object type the rise now writes has had no clean rig run yet. The plush's own table (rig run
// rv18: it also blocks the game's custom channels 9-13 and 22-31) was tried and dropped: in rig run rv20 two bodies hung 22 cm
// above the Landscape at one spot under a steady pull, held by something one of those channels blocks. The push a viewer
// feels is the puppet capsule's, which keeps colliding during the fall.
constexpr char kBodyResponses[] = "22000000000000000000000000000000";
static_assert(sizeof(kBodyResponses) == kAllChannels + 1, "one digit for each of the 32 channels");

// Show/hide the puppet's TWO kel body meshes -- the native mesh slot and its mesh_playerVisible child, both of which render.
// VISIBILITY only (SetVisibility, propagate=false): the mesh ASSETS are untouched, so a pak-loaded custom-skin asset keeps
// its component reference and cannot be GC'd during the flop. Forcing visible=true on the restore side is a safe no-op when
// nothing was hidden -- visible IS the puppet's normal state, forced at spawn -- so the restore needs no bookkeeping.
void SetPuppetKelMeshesVisible(void* puppetActor, bool visible) {
    E::SetSceneComponentVisibility(Pup::GetNativeBodyMeshComponent(puppetActor), visible, /*propagate=*/false);
    E::SetSceneComponentVisibility(Pup::GetMeshPlayerVisibleComponent(puppetActor), visible, /*propagate=*/false);
}

// True when `ref` was stamped in a world that is no longer the current one: the object went with its world, which no fall
// can prevent. False for an object with no world, and while the current world is unknown.
bool WorldChanged(const ue_wrap::CachedObjRef& ref) {
    void* const stamped = ref.StampedWorld();
    void* const current = ue_wrap::world_identity::CurrentWorld();
    return stamped && current && stamped != current;
}

// Whether the ragdoll drill runs (its row is not off). The collision-profile lines cost about 40 engine dispatches a rise and
// only the drill reads them, so the product rise does not say them.
bool DrillRuns() {
    static const bool on = ::coop::config::ResolveEnum(::coop::config_registry::rows::ragdoll_drill) != "off";
    return on;
}

// One component's collision profile, said once: the ragdoll drill compares the plush (the game's own body) with the fallen
// puppet's Mesh by it, and a change to kBodyResponses is read against the plush's live line.
//
// Every channel's response, one digit each (0 ignore 1 overlap 2 block, '-' unread) after the object type.
void LogChannels(const char* what, void* comp, int objectType) {
    char digits[kAllChannels + 1];
    for (int ch = 0; ch < kAllChannels; ++ch) {
        const int v = comp ? E::GetCollisionResponseToChannel(comp, static_cast<uint8_t>(ch)) : -1;
        digits[ch] = (v >= 0 && v <= 2) ? static_cast<char>('0' + v) : '-';
    }
    digits[kAllChannels] = '\0';
    UE_LOGI("PeerRagdoll: channels %s %p: object type=%d responses[0..31]=%s (0 ignore 1 overlap 2 block; - unread)", what, comp,
            objectType, digits);
}

void LogCollisionProfile(const char* what, void* comp) {
    if (!DrillRuns()) return;
    if (!comp) {
        UE_LOGI("PeerRagdoll: %s: no component", what);
        return;
    }
    LogChannels(what, comp, E::GetComponentCollisionObjectType(comp));
    UE_LOGI("PeerRagdoll: %s %ls (class %ls) %p: collision=%d (0 none 1 query 2 physics 3 both), object type=%d (2 Pawn, 5 PhysicsBody), "
            "responses WorldStatic=%d WorldDynamic=%d Pawn=%d PhysicsBody=%d (0 ignore 1 overlap 2 block; -1 unread)",
            what, R::ToString(R::NameOf(comp)).c_str(), R::ClassNameOf(comp).c_str(), comp, E::GetComponentCollisionEnabled(comp),
            E::GetComponentCollisionObjectType(comp), E::GetCollisionResponseToChannel(comp, kChannelWorldStatic),
            E::GetCollisionResponseToChannel(comp, kChannelWorldDynamic), E::GetCollisionResponseToChannel(comp, kChannelPawn),
            E::GetCollisionResponseToChannel(comp, kChannelPhysicsBody));
}

}  // namespace

uint64_t PeerRagdoll::NowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

// --- the edge, the pose stream, the owner's drive -----------------------------------------------------------------

bool PeerRagdoll::OnWireBit(bool ragdollBit, void* puppetActor, R::SlotId puppetIdx, uint8_t slot) {
    const bool gaveUp = CheckPendingTimeout();
    if (!ragdollBit) seenStanding_ = true;
    if (ragdollBit == wireState_) return gaveUp;
    wireState_ = ragdollBit;
    if (ragdollBit) {
        // The style is the host's row as it reads at this edge, and the fall keeps it to its end (the row may change
        // mid-fall; the next rise reads the new value).
        // The ragdoll drill's red `ragdoll_drill_style_ignored`: the captured style is always body.
        static const bool s_styleIgnored = ::coop::config::ResolveFlag(::coop::config_registry::rows::ragdoll_drill_style_ignored);
        style_ = (coop::peer_ragdoll_asset::PlushStyle() && !s_styleIgnored) ? Style::Plush : Style::Body;
        phase_ = Phase::Pending;
        pendingSinceMs_ = NowMs();
        rise_ = BodyRise{};
        follow_ = Follow{};
        coop::puppet_events::AnnounceFall(slot);
        return false;
    }
    if (phase_ == Phase::Shown) {
        if (style_ == Style::Plush) EndPlush(puppetActor, puppetIdx);
        else EndBody();
    }
    phase_ = Phase::Idle;
    return true;
}

PeerRagdoll::PoseResult PeerRagdoll::SetPose(const coop::net::RagdollPoseSnapshot& snap, void* puppetActor, R::SlotId puppetIdx,
                                             uint8_t slot) {
    if (CheckPendingTimeout()) return PoseResult::GaveUp;
    if (phase_ == Phase::Pending || phase_ == Phase::Shown) {
        follow_.streamed = FVector{snap.x, snap.y, snap.z};
        follow_.streamedVel = FVector{snap.linVelX, snap.linVelY, snap.linVelZ};
        follow_.haveStreamed = true;
    }
    if (phase_ == Phase::Pending) {
        // A puppet that is not live here is not read; the rise waits for the next packet (and the 2 s above).
        if (!puppetActor || !R::IsLiveAt(puppetActor, puppetIdx)) return PoseResult::NotShown;
        if (style_ == Style::Plush) {
            RisePlush(snap, puppetActor, puppetIdx);
            if (phase_ == Phase::Failed) return PoseResult::GaveUp;
        } else {
            RiseBody(snap, puppetActor, slot);
            if (phase_ == Phase::Failed) return PoseResult::GaveUp;
        }
    }
    if (phase_ != Phase::Shown) return PoseResult::NotShown;
    if (style_ == Style::Plush) {
        // The plush's pelvis rigid body is slaved to the sender's streamed linear and angular velocity, so the visible flop
        // TRACKS the real ragdoll. The streamed rotation is unread and stays on the wire untouched.
        void* const plush = plush_.Get();
        if (!plush) return PoseResult::NotShown;
        E::DriveRagdollBodyPelvisVelocity(plush, FVector{snap.linVelX, snap.linVelY, snap.linVelZ},
                                          FVector{snap.angVelX, snap.angVelY, snap.angVelZ});
        return PoseResult::Shown;
    }
    FollowPelvis(snap, puppetActor);
    return PoseResult::Shown;
}

PeerRagdoll::Drive PeerRagdoll::DriveAttached(void* puppetActor, R::SlotId puppetIdx) {
    if (CheckPendingTimeout()) return Drive::StoppedNow;
    if (phase_ != Phase::Shown) return Drive::Inactive;
    if (style_ == Style::Plush) {
        // The VISIBLE plushie body is the whole display; the (hidden-kel) puppet actor just rides the pelvis attach.
        if (plush_.Get()) return Drive::Attached;
        // Self-heal: the body was GC-killed mid-ragdoll, a level transition having reaped it. Recover NOW -- un-hide,
        // detach, clear -- so the puppet is not stuck invisible on a dead attachment.
        EndPlush(puppetActor, puppetIdx);
        phase_ = Phase::Failed;
        return Drive::StoppedNow;
    }
    // Under a body the follow places the puppet's actor and the Mesh is its own component: nothing to drive per frame.
    if (rise_.mesh.Get()) return Drive::Attached;
    GiveUp("the Mesh died under the display");
    return Drive::StoppedNow;
}

void PeerRagdoll::TeardownForDestroy() {
    // The plush is a SEPARATE actor that would otherwise outlive the puppet as an orphan. The cached reference is slot- and
    // world-checked, so a GC-recycled address isn't mistaken for it. No detach and no kel un-hide: the puppet actor (and its
    // meshes, a body's `Mesh` among them) is destroyed right after.
    if (void* const plush = plush_.Get()) E::DestroyActor(plush);
    plush_.Reset();
    rise_ = BodyRise{};
    follow_ = Follow{};
    wireState_ = false;  // a recycled puppet starts un-ragdolled + re-converges
    seenStanding_ = false;  // ... and its first fall is a late join again until a standing pose is read
    phase_ = Phase::Idle;
}

bool PeerRagdoll::CheckPendingTimeout() {
    if (phase_ != Phase::Pending || NowMs() - pendingSinceMs_ < kRiseTimeoutMs) return false;
    char why[96];
    std::snprintf(why, sizeof(why), "no ragdoll pose came within %llu ms of the edge",
                  static_cast<unsigned long long>(kRiseTimeoutMs));
    GiveUp(why);
    return true;
}

void PeerRagdoll::GiveUp(const char* why) {
    // A Mesh a world change took is no fault of ours: said at Info.
    const bool expected = style_ == Style::Body && WorldChanged(rise_.mesh);
    const char* const kind = style_ == Style::Plush ? "plush" : "body";
    if (expected) UE_LOGI("PeerRagdoll: the %s display ended: %s (the world changed); the puppet stands", kind, why);
    else UE_LOGE("PeerRagdoll: the %s rise did not complete: %s; the puppet stands", kind, why);
    if (style_ == Style::Body) UndoBody("undo");
    phase_ = Phase::Failed;
}

// --- reads for the owner -------------------------------------------------------------------------------------------

void* PeerRagdoll::OwnMesh() const {
    return (phase_ == Phase::Shown && style_ == Style::Body) ? rise_.mesh.Get() : nullptr;
}

void* PeerRagdoll::FlopComponent() const {
    if (phase_ != Phase::Shown) return nullptr;
    if (style_ == Style::Body) return rise_.mesh.Get();
    void* const plush = plush_.Get();
    return plush ? E::GetRagdollBodyMesh(plush) : nullptr;
}

bool PeerRagdoll::OwnsBody(void* actor) const {
    if (!actor || phase_ != Phase::Shown) return false;
    if (style_ == Style::Body) return actor == rise_.mesh.Get();
    // The plush is cleared only on the next drive, so a recycled address must not read as a body.
    return plush_.Get() == actor;
}

// --- the plush ----------------------------------------------------------------------------------------------------

void PeerRagdoll::RisePlush(const coop::net::RagdollPoseSnapshot& snap, void* puppetActor, R::SlotId) {
    // Spawn VOTV's own playerRagdoll_C VISIBLE at the STREAMED pelvis (a joiner's first rise has the puppet at its
    // placeholder): the game's plushie ragdoll, the full six-bone chain physics and the exact body single-player shows in
    // mirrors. Its Player field points at this puppet, and the spawn is DEATH-FREE: no ragdollMode.
    FRotator rot{};
    if (!E::TryGetActorRotation(puppetActor, rot)) {
        GiveUp("the puppet's rotation could not be read");
        return;
    }
    void* body = E::SpawnPlayerRagdollBody(puppetActor, FVector{snap.x, snap.y, snap.z}, rot);
    if (!body) {
        GiveUp("the playerRagdoll_C spawn failed");
        return;
    }
    // PELVIS-attach the puppet actor to the body: the position anchor (nameplate + recover hand-off follow the flop).
    if (!E::AttachActorToRagdollBody(puppetActor, body)) {
        E::DestroyActor(body);
        GiveUp("the puppet's pelvis attach failed");
        return;
    }
    plush_.Set(body);
    // The game's own body, read where it rises: the single-player collision profile a fallen peer's Mesh is compared with.
    LogCollisionProfile("plush root", E::RootComponentOf(body));
    LogCollisionProfile("plush mesh", E::GetRagdollBodyMesh(body));
    // Hide the standing kel for the flop -- otherwise it double-images over the plushie. The skin effect rig (belly light /
    // joint sparks) hides with it: floating sparks over an invisible body break the plushie trick.
    SetPuppetKelMeshesVisible(puppetActor, false);
    coop::skin_effects::SetRigVisible(puppetActor, false);
    phase_ = Phase::Shown;
    UE_LOGI("PeerRagdoll: RISE plush body=%p spawned at the streamed pelvis (%.0f,%.0f,%.0f), puppet pelvis-attached + kel "
            "meshes hidden", body, static_cast<double>(snap.x), static_cast<double>(snap.y), static_cast<double>(snap.z));
}

void PeerRagdoll::OnSkinChanged(void* puppetActor) {
    // A skin change tears the skin rig down and builds a new one visible: under the plush it hides again, as at the rise.
    if (phase_ == Phase::Shown && style_ == Style::Plush) coop::skin_effects::SetRigVisible(puppetActor, false);
}

void PeerRagdoll::EndPlush(void* puppetActor, R::SlotId puppetIdx) {
    if (puppetActor && R::IsLiveAt(puppetActor, puppetIdx)) {
        // Un-hide the kel meshes FIRST (their normal state), then detach (KeepWorld -- the puppet stays where the flop left
        // it; the next pose drives it back to the streamed pose) BEFORE destroying the body it's attached to.
        SetPuppetKelMeshesVisible(puppetActor, true);
        coop::skin_effects::SetRigVisible(puppetActor, true);
        E::DetachActorFromRagdollBody(puppetActor);
    }
    if (void* const plush = plush_.Get()) E::DestroyActor(plush);
    plush_.Reset();
    UE_LOGI("PeerRagdoll: END plush: kel meshes restored, puppet detached, plushie body destroyed");
}

// --- the body -----------------------------------------------------------------------------------------------------

void PeerRagdoll::RiseBody(const coop::net::RagdollPoseSnapshot& snap, void* puppetActor, uint8_t slot) {
    // (1) What the rise changes, saved first, as CachedObjRef objects where it is an object. The pelvis bone's name is
    // interned once here, for every packet's reads and writes after it.
    if (!E::InternBoneName(L"pelvis", rise_.pelvisBone)) {
        GiveUp("the pelvis bone name could not be made");
        return;
    }
    void* const mesh = Pup::GetNativeBodyMeshComponent(puppetActor);
    void* const child = Pup::GetMeshPlayerVisibleComponent(puppetActor);
    if (!mesh || !R::IsLive(mesh)) {
        GiveUp("the puppet's Mesh slot did not read");
        return;
    }
    void* const parent = E::GetComponentAttachParent(mesh);
    if (!parent) {
        GiveUp("the Mesh has no attach parent to return to");
        return;
    }
    rise_.mesh.Set(mesh);
    if (child && R::IsLive(child)) rise_.child.Set(child);
    rise_.parent.Set(parent);
    if (!E::GetComponentRelativeTransform(mesh, rise_.relLoc, rise_.relRot)) {
        GiveUp("the Mesh's relative transform did not read");
        return;
    }
    for (int ch = 0; ch < kChannels; ++ch)
        rise_.savedResp[static_cast<size_t>(ch)] = static_cast<int8_t>(E::GetCollisionResponseToChannel(mesh, static_cast<uint8_t>(ch)));
    rise_.savedObjectType = E::GetComponentCollisionObjectType(mesh);
    if (rise_.savedObjectType < 0) {
        GiveUp("the Mesh's object type did not read");
        return;
    }
    if (void* const ov = E::GetPhysicsAssetOverride(mesh)) rise_.savedAsset.Set(ov);

    // (2) A puppet carried by an ATV seat (or any attach parent) is let go first: the Mesh simulates from here, and the seat
    // owner seats it again at the fall's end. Its world transform is kept, so the placement below reads the same pelvis.
    coop::puppet_seat::ReleaseForFall(slot);
    // Every collision read comes after the release: the engine folds the actor's collision flag into them, and a seated
    // puppet's flag is off, so an earlier read would save 0 and the restore would write 0 back for good.
    rise_.savedCollision = E::GetComponentCollisionEnabled(mesh);
    if (rise_.savedCollision < 0) {
        GiveUp("the Mesh's collision did not read");
        return;
    }
    static_assert(kChannels == kAllChannels, "the saved table is the one the rise writes");

    // (3) PLACEMENT, by the rise's cause: whether this display ever read a standing pose of the puppet.
    //   LATE JOIN (none): the puppet stands at a placeholder and the plush lies. A Mesh whose pelvis lies over kPlaceCm from the
    //     streamed pelvis in XY is moved onto it in XY with its feet above the streamed pelvis's height, rotation kept.
    //   LIVE RISE (one was read): the puppet was streamed to where the sender stood a moment ago, but the streamed pelvis is the
    //     plush mid-fall, a few dozen cm below the standing one, and the feet rule there lifts the body about a metre into the
    //     air. Height never decides; only a lag over kLiveMoveXyCm, far beyond interpolation, moves the Mesh, in XY with its
    //     height kept.
    // The pelvis is read again right after it: the drill judges those numbers, since the follow and the physics move it next.
    // The ragdoll drill's red `ragdoll_drill_feet_live`: a live rise takes the late join's rule.
    static const bool s_feetLive = ::coop::config::ResolveFlag(::coop::config_registry::rows::ragdoll_drill_feet_live);
    const bool live = seenStanding_ && !s_feetLive;
    const FVector streamed{snap.x, snap.y, snap.z};
    FVector pelvis{};
    if (!E::GetBoneWorldLocation(mesh, rise_.pelvisBone, pelvis)) {
        GiveUp("the Mesh's pelvis did not read");
        return;
    }
    const float dx = streamed.X - pelvis.X, dy = streamed.Y - pelvis.Y, dz = streamed.Z - pelvis.Z;
    const float apartCm = std::sqrt(dx * dx + dy * dy);
    if (apartCm > (live ? kLiveMoveXyCm : kPlaceCm)) {
        rise_.placed = true;  // before the call: the undo puts the Mesh back whatever the call said
        if (!(live ? PlaceXyOnStreamed(mesh, pelvis, streamed) : PlaceStandingOnStreamed(mesh, pelvis, streamed))) {
            GiveUp("the Mesh could not be placed over the streamed pelvis");
            return;
        }
        if (live)
            UE_LOGI("PeerRagdoll: live rise: the puppet stood %.0f cm from the streamed pelvis in XY (over %.0f): the Mesh moved onto "
                    "it in XY only, its height kept", static_cast<double>(apartCm), static_cast<double>(kLiveMoveXyCm));
    }
    FVector placedPelvis{};
    if (!E::GetBoneWorldLocation(mesh, rise_.pelvisBone, placedPelvis)) {
        GiveUp("the Mesh's pelvis did not read after the placement");
        return;
    }
    rise_.placedXyCm = std::hypot(streamed.X - placedPelvis.X, streamed.Y - placedPelvis.Y);
    rise_.placedAboveCm = placedPelvis.Z - streamed.Z;

    // (4) to (8).
    if (!RunBodySteps(mesh, puppetActor)) return;
    phase_ = Phase::Shown;
    ReadFollowTuning();
    UE_LOGI("PeerRagdoll: RISE body (%s) puppet=%p Mesh=%p parent=%p: placed=%d (pelvis %.0f cm from the streamed pelvis in XY, %.0f "
            "cm in Z), placed pelvis now (%.0f,%.0f,%.0f), %.0f cm from the streamed pelvis in XY and %.0f cm above it, saved "
            "collision=%d override=%p relative=(%.1f,%.1f,%.1f)/(%.1f,%.1f,%.1f)",
            live ? "live" : "late join", puppetActor, mesh, parent, rise_.placed ? 1 : 0, static_cast<double>(apartCm),
            static_cast<double>(dz), static_cast<double>(placedPelvis.X), static_cast<double>(placedPelvis.Y),
            static_cast<double>(placedPelvis.Z), static_cast<double>(rise_.placedXyCm), static_cast<double>(rise_.placedAboveCm),
            rise_.savedCollision, rise_.savedAsset.Get(), static_cast<double>(rise_.relLoc.X), static_cast<double>(rise_.relLoc.Y),
            static_cast<double>(rise_.relLoc.Z), static_cast<double>(rise_.relRot.Pitch), static_cast<double>(rise_.relRot.Yaw),
            static_cast<double>(rise_.relRot.Roll));
}

// Steps 4 to 8 of the rise: the asset, collision and responses, detach keeping the world transform, hide the child, simulate
// and refuse when no body is awake. Each step's "ran" flag is set BEFORE its calls, so a failure gives the rise up with every
// step that was tried undone (UndoBody's order), whatever its calls answered. Returns false after a give-up.
bool PeerRagdoll::RunBodySteps(void* mesh, void* puppetActor) {
    void* const asset = coop::peer_ragdoll_asset::Prepared();
    if (!asset) {
        GiveUp("the physics asset is not prepared (the peer_ragdoll_asset lines at world-ready say why)");
        return false;
    }
    rise_.assetSet = true;
    if (!E::SetSkeletalPhysicsAsset(mesh, asset, true)) {
        GiveUp("SetPhysicsAsset did not run");
        return false;
    }
    rise_.collisionSet = true;
    const bool collisionOk = E::SetComponentCollisionEnabled(mesh, kCollisionQueryAndPhysics);
    // A fallen body is a physics body (the character Mesh is Pawn-typed, and a Pawn-typed body collides with its own limbs)
    // answering kBodyResponses, so it blocks the world and no pawn. The type comes before the responses, which it leaves as
    // they are.
    rise_.objTypeSet = true;
    const bool objTypeOk = E::SetComponentCollisionObjectType(mesh, kChannelPhysicsBody);
    rise_.respSet = true;
    bool respOk = true;
    for (int ch = 0; ch < kAllChannels; ++ch)
        respOk &= E::SetCollisionResponseToChannel(mesh, static_cast<uint8_t>(ch), static_cast<uint8_t>(kBodyResponses[ch] - '0'));
    // The puppet actor's capsule is left colliding: it is the push a standing viewer feels from a fallen peer (the plush's own
    // body pushes nobody, rig run rv18), and it meets neither the Mesh (which ignores Pawn) nor the world differently from a
    // standing puppet.
    // The ragdoll drill's red `ragdoll_drill_capsule_aside`: the capsule collides with nothing for the fall, so nothing pushes.
    static const bool s_capsuleAside = ::coop::config::ResolveFlag(::coop::config_registry::rows::ragdoll_drill_capsule_aside);
    bool capsuleOk = true;
    if (s_capsuleAside) {
        rise_.capsuleAside = true;
        void* const capsule = E::RootComponentOf(puppetActor);
        rise_.savedCapsuleCollision = capsule ? E::GetComponentCollisionEnabled(capsule) : -1;
        if (capsule) rise_.capsule.Set(capsule);
        capsuleOk = capsule && rise_.savedCapsuleCollision >= 0 && E::SetComponentCollisionEnabled(capsule, kCollisionNone);
    }
    rise_.detached = true;
    const bool detachOk = E::DetachComponentKeepWorld(mesh);
    if (!collisionOk || !objTypeOk || !respOk || !capsuleOk || !detachOk) {
        char why[144];
        std::snprintf(why, sizeof(why),
                      "a collision or attach call did not run (collision=%d object type=%d responses=%d capsule=%d detach=%d)",
                      collisionOk ? 1 : 0, objTypeOk ? 1 : 0, respOk ? 1 : 0, capsuleOk ? 1 : 0, detachOk ? 1 : 0);
        GiveUp(why);
        return false;
    }
    if (void* const child = rise_.child.Get()) {
        rise_.childHidden = true;
        E::SetComponentVisible(child, false, false);
    }
    // The Mesh is not touched for visibility: the standing puppet never hides it (its child's visibility cascades through
    // it), and the plush display, the only hider, has ended before a body rises.
    rise_.simulating = true;
    // The ragdoll drill's red `ragdoll_drill_no_simulate`: no simulate call and no awake refusal, so the Mesh is shown frozen.
    static const bool s_noSimulate = ::coop::config::ResolveFlag(::coop::config_registry::rows::ragdoll_drill_no_simulate);
    if (!s_noSimulate) {
        if (!E::SetAllBodiesSimulate(mesh, true)) {
            GiveUp("SetAllBodiesSimulatePhysics did not run");
            return false;
        }
        bool awake = false;
        if (!E::ReadAnyBodyAwake(mesh, awake) || !awake) {
            GiveUp("no body is awake after the simulate call");
            return false;
        }
    }
    UE_LOGI("PeerRagdoll: rise steps ran: asset=%ls set, collision QueryAndPhysics, responses set on all %d channels (WorldStatic and WorldDynamic block, the rest ignore), "
            "capsule aside=%d, detached keeping world, child hidden=%d, all bodies simulating, awake; Mesh object type=%d "
            "(was %d; 2 Pawn, 5 PhysicsBody)",
            R::ToString(R::NameOf(asset)).c_str(), kAllChannels, s_capsuleAside ? 1 : 0, rise_.childHidden ? 1 : 0,
            E::GetComponentCollisionObjectType(mesh), rise_.savedObjectType);
    if (DrillRuns()) LogChannels("body mesh after the rise", mesh, E::GetComponentCollisionObjectType(mesh));
    return true;
}

// Undo what the rise did, only the steps that ran: the order of the end and of a rise that failed. The order is not the
// rise's reverse: the simulation stops, the Mesh goes back under its parent, then the saved collision state is written
// (asset, collision, object type, responses, capsule) and the child shows last. Each restore writes one saved value and none
// reads another's result, so the order between them decides nothing.
void PeerRagdoll::UndoBody(const char* why) {
    void* const mesh = rise_.mesh.Get();
    const bool hadSim = rise_.simulating, hadDetach = rise_.detached, hadAsset = rise_.assetSet,
               hadColl = rise_.collisionSet, hadObjType = rise_.objTypeSet, hadResp = rise_.respSet, hadCapsule = rise_.capsuleAside,
               hadChild = rise_.childHidden, hadPlace = rise_.placed;
    const bool ranAny =
        hadSim || hadDetach || hadAsset || hadColl || hadObjType || hadResp || hadCapsule || hadChild || hadPlace;
    if (!mesh) {
        if (ranAny && WorldChanged(rise_.mesh)) UE_LOGI("PeerRagdoll: %s: the Mesh went with its world -- nothing to restore", why);
        else if (ranAny) UE_LOGW("PeerRagdoll: %s: the Mesh is gone -- nothing to restore", why);
        rise_ = BodyRise{};
        return;
    }
    bool stopOk = true, attachOk = true, assetOk = true, collOk = true, objTypeOk = true, respOk = true, capsuleOk = true,
         childOk = true;
    if (hadSim) stopOk = E::SetAllBodiesSimulate(mesh, false);
    // The ragdoll drill's red `ragdoll_drill_no_restore`: the re-attach is skipped, so the Mesh stays where the fall left it.
    static const bool s_noRestore = ::coop::config::ResolveFlag(::coop::config_registry::rows::ragdoll_drill_no_restore);
    if (hadDetach) {
        void* const parent = rise_.parent.Get();
        if (!s_noRestore)
            attachOk = parent && E::AttachComponentSnapToTarget(mesh, parent) &&
                       E::SetComponentRelativeTransform(mesh, rise_.relLoc, rise_.relRot);
    } else if (hadPlace) {
        attachOk = E::SetComponentRelativeTransform(mesh, rise_.relLoc, rise_.relRot);  // still under its parent: put it back
    }
    if (hadAsset) assetOk = E::SetSkeletalPhysicsAsset(mesh, rise_.savedAsset.Get(), true);
    if (hadColl && rise_.savedCollision >= 0)
        collOk = E::SetComponentCollisionEnabled(mesh, static_cast<uint8_t>(rise_.savedCollision));
    if (hadObjType && rise_.savedObjectType >= 0)
        objTypeOk = E::SetComponentCollisionObjectType(mesh, static_cast<uint8_t>(rise_.savedObjectType));
    if (hadResp) {
        for (int ch = 0; ch < kChannels; ++ch) {
            const int8_t saved = rise_.savedResp[static_cast<size_t>(ch)];
            if (saved < 0) continue;
            respOk &= E::SetCollisionResponseToChannel(mesh, static_cast<uint8_t>(ch), static_cast<uint8_t>(saved));
        }
    }
    if (hadCapsule) {
        // After the Mesh is back under its parent. A capsule gone with its world has nothing to restore; one that was none at the
        // rise was not changed.
        void* const comp = rise_.capsule.Get();
        if (comp && rise_.savedCapsuleCollision > 0)
            capsuleOk = E::SetComponentCollisionEnabled(comp, static_cast<uint8_t>(rise_.savedCapsuleCollision));
    }
    if (hadChild) {
        void* const child = rise_.child.Get();
        childOk = child && E::SetComponentVisible(child, true, false);
    }
    if (ranAny)
        UE_LOGI("PeerRagdoll: %s: restore -- stop simulating=%d%s, re-attach at the saved relative transform=%d%s, asset=%d%s, "
                "collision=%d%s (was %d), object type=%d%s (was %d), responses=%d%s, capsule=%d%s, child shown=%d%s",
                why, stopOk ? 1 : 0, hadSim ? "" : "(not run)", attachOk ? 1 : 0, (hadDetach || hadPlace) ? "" : "(not run)",
                assetOk ? 1 : 0, hadAsset ? "" : "(not run)", collOk ? 1 : 0, hadColl ? "" : "(not run)", rise_.savedCollision,
                objTypeOk ? 1 : 0, hadObjType ? "" : "(not run)", rise_.savedObjectType, respOk ? 1 : 0, hadResp ? "" : "(not run)", capsuleOk ? 1 : 0, hadCapsule ? "" : "(not run)", childOk ? 1 : 0,
                hadChild ? "" : "(not run)");
    rise_ = BodyRise{};
}

void PeerRagdoll::EndBody() {
    SayFollowEnd();  // before the restore moves the Mesh
    UndoBody("end");
}

}  // namespace coop

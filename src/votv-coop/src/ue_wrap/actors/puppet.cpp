#include "ue_wrap/actors/puppet.h"
#include "puppet_internal.h"  // offset templates, g_meshComp, LiveAnimInstance

#include "ue_wrap/actors/anim_state_machine.h"

#include "ue_wrap/engine/engine.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/component_calls.h"  // SetActive (the body's flame)
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/reflected_offset.h"

#include <windows.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>

namespace ue_wrap::puppet {

namespace P = profile;
namespace R = reflection;
namespace E = engine;
namespace GT = game_thread;

// Puppet actor -> its cached SkeletalMeshComponent, so Drive() does not walk GUObjectArray
// every frame.
std::unordered_map<void*, ue_wrap::CachedObjRef> g_meshComp;

// The live AnimInstance running on a SkeletalMeshComponent.
void* LiveAnimInstance(void* skeletalMeshComponent) {
    return ReadPtr(skeletalMeshComponent, P::off::USkeletalMesh_AnimScriptInstance);
}

namespace {

// The puppet's animation is driven by writing Velocity + MovementMode on its OWN
// CharacterMovement each tick; the CMC tick is parked, so those fields are ours to own. The
// AnimBP's BlueprintUpdateAnimation reads Velocity through Pawn -> Pawn.CMC on its own, exactly
// as it does for the possessed local player, so the speed behaves the same with no AnimInstance
// pointer plumbing. It does not read MovementMode: the leg IK and the `center` ModifyBone live
// only in normalState's cached pose, and atvState plays the sit animation directly.

// ---- kerfur head-look --------------------------------------------------------
// Guard for every lookAt / customLookAt access: is this AnimInstance a kerfur-family AnimBP?
// A different AnimBP holds unrelated fields at those offsets, so an unguarded write would
// corrupt foreign state. The class pointer resolves once and caches; it re-resolves while
// still null, because the BP class loads with the level and may arrive after the first NPC
// streams in.
bool IsKerfurAnimBP(void* anim) {
    if (!anim || !R::IsLive(anim)) return false;  // guard the raw ClassOf read against a GC'd AnimInstance
    static void* kerfurAnimClass = nullptr;
    if (!kerfurAnimClass) kerfurAnimClass = R::FindClass(P::name::AnimBPKerfurRegularClass);
    if (!kerfurAnimClass) return false;
    void* cls = R::ClassOf(anim);
    if (!cls) return false;
    if (cls == kerfurAnimClass) return true;
    void* kerfurBases[1] = { kerfurAnimClass };  // match the codebase's void* const* IsDescendantOfAny pattern
    return R::IsDescendantOfAny(cls, kerfurBases, 1);  // skerfuro / skeleton AnimBP variants subclass it
}

// An NPC's body skeletal-mesh component, the native ACharacter::Mesh slot. Real kerfur NPCs
// run the AnimBP on that slot and show their visible body there -- their own component list
// holds only particles, static meshes and outfits -- unlike mainPlayer_C, which uses
// mesh_playerVisible. Null if not resolvable.
void* NpcBodyMesh(void* actor) {
    if (!actor || !R::IsLive(actor)) return nullptr;
    void* mesh = ReadPtr(actor, P::off::ACharacter_Mesh);
    if (!mesh || !R::IsLive(mesh)) return nullptr;
    return mesh;
}

// That mesh's live AnimInstance. Null if not resolvable.
void* NpcBodyAnimInstance(void* actor) {
    void* mesh = NpcBodyMesh(actor);
    return mesh ? LiveAnimInstance(mesh) : nullptr;
}

// Read and write the kerfur head-look on an already-resolved AnimInstance. Class-gated, and
// the offsets are reflection-resolved so a recook cannot silently move them. The write also
// sets customLookAt, which stops the AnimInstance's own BlueprintUpdateAnimation from
// overwriting lookAt with the local player's camera.
bool ReadLookAtOnAnim(void* anim, FVector& out) {
    if (!IsKerfurAnimBP(anim)) return false;
    const int32_t off = ue_wrap::reflected_offset::AnimBP_kerfur_lookAt();
    if (off < 0) return false;
    out = ReadAt<FVector>(anim, off);
    return true;
}
void WriteLookAtOnAnim(void* anim, const FVector& target) {
    if (!IsKerfurAnimBP(anim)) return;
    const int32_t lookOff   = ue_wrap::reflected_offset::AnimBP_kerfur_lookAt();
    const int32_t customOff = ue_wrap::reflected_offset::AnimBP_kerfur_customLookAt();
    if (lookOff < 0 || customOff < 0) return;
    WriteAt<FVector>(anim, lookOff, target);
    WriteAt<bool>(anim, customOff, true);
    static bool s_loggedDrive = false;
    if (!s_loggedDrive) { s_loggedDrive = true;
        UE_LOGI("puppet: kerfur head-look drive active -- wrote lookAt=(%.0f,%.0f,%.0f) + customLookAt=true (first; class-gate passed)",
                target.X, target.Y, target.Z); }
}

// The head-look state-gate defeat hook lives in puppet_spawn.cpp, beside its only install
// site on the spawn path.
}  // namespace

void* GetMeshPlayerVisibleAsset(void* mainPlayerPawn) {
    if (!mainPlayerPawn) return nullptr;
    void* comp = ReadPtr(mainPlayerPawn, P::off::AmainPlayer_mesh_playerVisible);
    if (!comp) {
        UE_LOGW("puppet: local mesh_playerVisible component null");
        return nullptr;
    }
    void* meshAsset = ReadPtr(comp, P::off::USkinnedMesh_SkeletalMesh);
    UE_LOGI("puppet: local skin = %ls (comp=%p asset=%p)",
            R::ClassNameOf(meshAsset).c_str(), comp, meshAsset);
    // Snapshot the local working body's AnimBP state so the puppet dump taken at spawn can be
    // diffed against it: if the puppet renders as a stick, the diff names the variable to set.
    DumpAnimState(L"local", comp);
    return meshAsset;
}

void* GetMeshPlayerVisibleComponent(void* mainPlayerPawn) {
    if (!mainPlayerPawn) return nullptr;
    return ReadPtr(mainPlayerPawn, P::off::AmainPlayer_mesh_playerVisible);
}

void* GetMeshPlayerVisibleAnimClass(void* mainPlayerPawn) {
    if (!mainPlayerPawn) return nullptr;
    void* comp = ReadPtr(mainPlayerPawn, P::off::AmainPlayer_mesh_playerVisible);
    if (!comp) return nullptr;
    void* animClass = ReadPtr(comp, P::off::USkeletalMesh_AnimClass);
    UE_LOGI("puppet: local AnimClass = %ls (%p)", R::ClassNameOf(animClass).c_str(), animClass);
    return animClass;
}

void* GetNativeBodyMeshComponent(void* mainPlayerActor) {
    if (!mainPlayerActor) return nullptr;
    return ReadPtr(mainPlayerActor, P::off::ACharacter_Mesh);
}

void* GetComponentSkeletalMeshAsset(void* skinnedComponent) {
    if (!skinnedComponent) return nullptr;
    return ReadPtr(skinnedComponent, P::off::USkinnedMesh_SkeletalMesh);
}

void* GetSkeletalMeshComponent(void* puppetActor) {
    if (!puppetActor) return nullptr;
    // A destroyed puppet (a level change) takes its component with it. Drop the stale entry
    // rather than return a dangling pointer that the caller would read AnimScriptInstance from.
    if (!R::IsLive(puppetActor)) { g_meshComp.erase(puppetActor); return nullptr; }
    auto it = g_meshComp.find(puppetActor);
    if (it != g_meshComp.end()) {
        // The actor can outlive its child component for a tick mid-teardown, because UE finalises
        // sub-objects first. A live actor with a dying cached component must not hand back the
        // dying pointer; treat it as a cache miss, drop the entry, and re-resolve below.
        if (void* liveComp = it->second.Get()) return liveComp;  // slot-validated
        g_meshComp.erase(it);
    }
    // On a cache miss, read mesh_playerVisible directly. mainPlayer_C carries four
    // SkeletalMeshComponents (the native ACharacter::Mesh slot, mesh_playerVisible, arms and
    // playermodel), and a child-object scan returns whichever comes first in GUObjectArray order
    // -- on this class the native Mesh slot, which is typically hidden and carries no AnimBP. The
    // driver would then dispatch to the wrong AnimInstance. MainPlayer is the only puppet kind, so
    // the direct read is the whole resolver.
    void* comp = ReadPtr(puppetActor, P::off::AmainPlayer_mesh_playerVisible);
    if (comp && !R::IsLive(comp)) comp = nullptr;
    if (comp) g_meshComp[puppetActor].Set(comp);  // fresh + just-IsLive'd above
    return comp;
}

void DumpKerfurHeadGraph(void* skeletalMeshComponent) {
    void* anim = LiveAnimInstance(skeletalMeshComponent);
    if (!anim) { UE_LOGW("puppet: DumpKerfurHeadGraph: no AnimInstance"); return; }
    auto bn = reinterpret_cast<uint8_t*>(anim);
    // BoneToModify's FName sits at the head of the FBoneReference.
    auto boneName = [bn](size_t nodeOff) {
        return *reinterpret_cast<R::FName*>(bn + nodeOff + P::anim::LookAtMod_BoneToModify);
    };
    auto alpha = [bn](size_t nodeOff) {
        return *reinterpret_cast<float*>(bn + nodeOff + P::anim::SkelCtl_Alpha);
    };
    auto alphaBool = [bn](size_t nodeOff) {
        return *reinterpret_cast<bool*>(bn + nodeOff + P::anim::SkelCtl_bAlphaBoolEnabled);
    };
    auto lookAtTargetComp = [bn](size_t nodeOff) {
        // FBoneSocketTarget's first qword is the TWeakObjectPtr<USkeletalMeshComponent>.
        return *reinterpret_cast<void**>(bn + nodeOff + P::anim::LookAt_LookAtTarget);
    };
    auto lookAtLoc = [bn](size_t nodeOff) {
        return *reinterpret_cast<FVector*>(bn + nodeOff + P::anim::LookAt_LookAtLocation);
    };
    UE_LOGI("puppet: DumpKerfurHeadGraph anim=%p", anim);
    UE_LOGI("  LookAt_1  @0x%04zX BoneToModify='%ls' alpha=%.2f boolEnabled=%d "
            "lookAtTargetComp=%p lookAtLoc=(%.0f,%.0f,%.0f)",
            P::anim::kKerfurLookAt_1, R::ToString(boneName(P::anim::kKerfurLookAt_1)).c_str(),
            alpha(P::anim::kKerfurLookAt_1), (int)alphaBool(P::anim::kKerfurLookAt_1),
            lookAtTargetComp(P::anim::kKerfurLookAt_1),
            lookAtLoc(P::anim::kKerfurLookAt_1).X, lookAtLoc(P::anim::kKerfurLookAt_1).Y, lookAtLoc(P::anim::kKerfurLookAt_1).Z);
    UE_LOGI("  LookAt    @0x%04zX BoneToModify='%ls' alpha=%.2f boolEnabled=%d "
            "lookAtTargetComp=%p lookAtLoc=(%.0f,%.0f,%.0f)",
            P::anim::kKerfurLookAt, R::ToString(boneName(P::anim::kKerfurLookAt)).c_str(),
            alpha(P::anim::kKerfurLookAt), (int)alphaBool(P::anim::kKerfurLookAt),
            lookAtTargetComp(P::anim::kKerfurLookAt),
            lookAtLoc(P::anim::kKerfurLookAt).X, lookAtLoc(P::anim::kKerfurLookAt).Y, lookAtLoc(P::anim::kKerfurLookAt).Z);
    const size_t mbOffs[7] = {
        P::anim::kKerfurModifyBone_6, P::anim::kKerfurModifyBone_5, P::anim::kKerfurModifyBone_4,
        P::anim::kKerfurModifyBone_3, P::anim::kKerfurModifyBone_2, P::anim::kKerfurModifyBone_1,
        P::anim::kKerfurModifyBone,
    };
    const char* mbLabels[7] = {"ModifyBone_6","ModifyBone_5","ModifyBone_4","ModifyBone_3","ModifyBone_2","ModifyBone_1","ModifyBone"};
    for (int i = 0; i < 7; ++i) {
        const float* rot = reinterpret_cast<float*>(bn + mbOffs[i] + P::anim::ModBone_Rotation);
        const uint8_t mode = *(bn + mbOffs[i] + P::anim::ModBone_RotationMode);
        UE_LOGI("  %-12s @0x%04zX BoneToModify='%ls' alpha=%.2f boolEnabled=%d rot=(P=%.1f Y=%.1f R=%.1f) rotMode=%u",
                mbLabels[i], mbOffs[i], R::ToString(boneName(mbOffs[i])).c_str(),
                alpha(mbOffs[i]), (int)alphaBool(mbOffs[i]),
                rot[0], rot[1], rot[2], static_cast<unsigned>(mode));
    }
}

void DumpAnimState(const wchar_t* label, void* skeletalMeshComponent) {
    void* anim = LiveAnimInstance(skeletalMeshComponent);
    if (!anim) {
        UE_LOGW("puppet: [%ls] AnimInstance NULL (comp=%p) -> mesh has no live AnimBP "
                "(would render as a static/reference-pose stick)", label, skeletalMeshComponent);
        return;
    }
    const float spd = ReadAt<float>(anim, ue_wrap::reflected_offset::AnimBP_kerfur_spd());
    const float walkSpeed = ReadAt<float>(anim, ue_wrap::reflected_offset::AnimBP_kerfur_walkSpeed());
    // animWalkAlpha and animWalkRate are dumped as observable AnimBP state only. They do not gate
    // idle-versus-walk: the local body walks with animWalkAlpha at 0. spd is the locomotion
    // driver, the BlendSpace X input.
    const float animWalkAlpha = ReadAt<float>(anim, ue_wrap::reflected_offset::AnimBP_kerfur_animWalkAlpha());
    const float animWalkRate = ReadAt<float>(anim, ue_wrap::reflected_offset::AnimBP_kerfur_animWalkRate());
    void* pawn = ReadPtr(anim, ue_wrap::reflected_offset::AnimBP_kerfur_Pawn());
    void* ctrl = ReadPtr(anim, ue_wrap::reflected_offset::AnimBP_kerfur_Controller());
    void* movement = ReadPtr(anim, ue_wrap::reflected_offset::AnimBP_kerfur_Movement());
    void* kerfur = ReadPtr(anim, ue_wrap::reflected_offset::AnimBP_kerfur_kerfur());
    const bool useLegIK = ReadAt<bool>(anim, ue_wrap::reflected_offset::AnimBP_kerfur_useLegIK());
    const bool isFace = ReadAt<bool>(anim, ue_wrap::reflected_offset::AnimBP_kerfur_isFace());
    const bool lookingAtPlayer = ReadAt<bool>(anim, ue_wrap::reflected_offset::AnimBP_kerfur_lookingAtPlayer());
    UE_LOGI("puppet: [%ls] AnimInstance=%ls(%p) spd=%.1f walkSpeed=%.1f "
            "animWalkAlpha=%.2f animWalkRate=%.2f "
            "Pawn=%p Controller=%p Movement=%p kerfur=%p "
            "useLegIK=%d isFace=%d lookingAtPlayer=%d",
            label, R::ClassNameOf(anim).c_str(), anim, spd, walkSpeed,
            animWalkAlpha, animWalkRate,
            pawn, ctrl, movement, kerfur, useLegIK, isFace, lookingAtPlayer);
}

void DriveHeadLookAtWorld(void* puppetActor, const FVector& worldTarget) {
    void* comp = GetSkeletalMeshComponent(puppetActor);
    // The actor slot can still pass IsLive for a tick while its child component is being torn
    // down, so re-check the component before reading its AnimScriptInstance.
    if (!comp || !R::IsLive(comp)) return;
    void* anim = LiveAnimInstance(comp);
    if (!anim) return;

    // Drive the head through the kerfur native lookAt pipeline. The visible head and neck twist
    // comes from two FAnimNode_LookAt nodes -- head at alpha 1.0, neck at 0.5, 45 degrees of clamp
    // each -- aiming at the AnimBP's lookAt vector, which a native PropertyAccess fast-path copies
    // into LookAtLocation every tick. Writing lookAt with customLookAt set therefore makes our
    // world target the nodes' input, and stops BlueprintUpdateAnimation from re-aiming lookAt at
    // the local PlayerCameraManager, which would make every puppet head track the observer.
    // This is the same write DriveKerfurLookAt uses for an NPC mirror, applied to the puppet's own
    // instances, so NPC head-follow is untouched.
    WriteLookAtOnAnim(anim, worldTarget);

    // The puppet renders two overlapped bodies: mesh_playerVisible is attached to the native
    // ACharacter::Mesh slot with the same skin asset, and each ticks its own kerfur AnimInstance.
    // In single-player the two stay identical because both auto-aim lookAt at the same local
    // camera; driving only one breaks that, and the un-driven head keeps following the observer.
    // Drive both with the same target. Each write is class-gated, and the dedupe guard covers a
    // future single-mesh refactor.
    void* meshSlot = ReadPtr(puppetActor, P::off::ACharacter_Mesh);
    if (meshSlot && meshSlot != comp && R::IsLive(meshSlot)) {
        if (void* slotAnim = LiveAnimInstance(meshSlot)) {
            if (slotAnim != anim) WriteLookAtOnAnim(slotAnim, worldTarget);
        }
    }
}

namespace {

// The AnimInstances of the puppet's two rendered bodies (null where one does not resolve).
void OnAtvAnims(void* puppetActor, void* (&anims)[2]) {
    anims[0] = anims[1] = nullptr;
    void* comp = GetSkeletalMeshComponent(puppetActor);
    if (comp && R::IsLive(comp)) anims[0] = LiveAnimInstance(comp);
    void* meshSlot = ReadPtr(puppetActor, P::off::ACharacter_Mesh);
    if (meshSlot && meshSlot != comp && R::IsLive(meshSlot)) anims[1] = LiveAnimInstance(meshSlot);
    if (anims[1] == anims[0]) anims[1] = nullptr;
}

}  // namespace

bool SetOnAtv(void* puppetActor, bool on) {
    const int32_t off = ue_wrap::reflected_offset::AnimBP_kerfur_isOnAtv();
    if (off < 0 || !puppetActor || !R::IsLive(puppetActor)) return false;
    void* anims[2];
    OnAtvAnims(puppetActor, anims);
    bool any = false;
    for (void* anim : anims) {
        if (!anim || !IsKerfurAnimBP(anim)) continue;
        *reinterpret_cast<bool*>(static_cast<uint8_t*>(anim) + off) = on;
        any = true;
    }
    return any;
}

bool SetNpcOnAtv(void* npcActor, bool on) {
    const int32_t off = ue_wrap::reflected_offset::AnimBP_kerfur_isOnAtv();
    void* const anim = NpcBodyAnimInstance(npcActor);
    if (off < 0 || !anim || !IsKerfurAnimBP(anim)) return false;
    *reinterpret_cast<bool*>(static_cast<uint8_t*>(anim) + off) = on;
    return true;
}

bool GetOnAtv(void* puppetActor, bool& out) {
    const int32_t off = ue_wrap::reflected_offset::AnimBP_kerfur_isOnAtv();
    if (off < 0 || !puppetActor || !R::IsLive(puppetActor)) return false;
    void* anims[2];
    OnAtvAnims(puppetActor, anims);
    bool any = false, all = true;
    for (void* anim : anims) {
        if (!anim || !IsKerfurAnimBP(anim)) continue;
        all = all && *reinterpret_cast<const bool*>(static_cast<const uint8_t*>(anim) + off);
        any = true;
    }
    if (any) out = all;
    return any;
}

bool ReadBodyAnimVars(void* skelMeshComp, BodyAnimVars& out) {
    void* const anim = skelMeshComp && R::IsLive(skelMeshComp) ? LiveAnimInstance(skelMeshComp) : nullptr;
    if (!anim || !IsKerfurAnimBP(anim)) return false;
    const int32_t atvOff = ue_wrap::reflected_offset::AnimBP_kerfur_isOnAtv();
    const int32_t ikOff = ue_wrap::reflected_offset::AnimBP_kerfur_useLegIK();
    const int32_t centerOff = ue_wrap::reflected_offset::AnimBP_kerfur_offsetCenter();
    if (atvOff < 0 || ikOff < 0 || centerOff < 0) return false;
    out.isOnAtv = ReadAt<bool>(anim, atvOff);
    out.useLegIK = ReadAt<bool>(anim, ikOff);
    out.offsetCenter = ReadAt<FVector>(anim, centerOff);
    return true;
}

bool ReadSeatPoseState(void* skelMeshComp, SeatPoseState& out) {
    void* const anim = skelMeshComp && R::IsLive(skelMeshComp) ? LiveAnimInstance(skelMeshComp) : nullptr;
    if (!anim || !IsKerfurAnimBP(anim)) return false;
    static void* s_nameFn = nullptr, *s_elapsedFn = nullptr, *s_fadeFn = nullptr;
    if (!s_nameFn || !s_elapsedFn || !s_fadeFn) {
        void* const cls = R::FindClass(P::name::AnimInstanceClass);
        if (!cls) return false;
        s_nameFn = R::FindFunction(cls, P::name::GetCurrentStateNameFn);
        s_elapsedFn = R::FindFunction(cls, P::name::GetCurrentStateElapsedFn);
        s_fadeFn = R::FindFunction(cls, P::name::GetTransitionCrossfadeFn);
        if (!s_nameFn || !s_elapsedFn || !s_fadeFn) return false;
    }
    // atvState's machine, by the index its class's anim nodes give it (never a guessed one); its two
    // transitions are to and from atvState.
    const int32_t machine = anim_state_machine::MachineIndexInState(anim, P::name::AnimBPKerfurNormalState,
                                                                     P::name::AnimBPKerfurAtvState);
    if (machine < 0) return false;
    constexpr int32_t kTransitions = 2;
    ParamFrame nf(s_nameFn);
    nf.Set<int32_t>(L"MachineIndex", machine);
    ParamFrame ef(s_elapsedFn);
    ef.Set<int32_t>(L"MachineIndex", machine);
    if (!Call(anim, nf) || !Call(anim, ef)) return false;
    float fade = 0.f;
    for (int32_t t = 0; t < kTransitions; ++t) {
        ParamFrame ff(s_fadeFn);
        ff.Set<int32_t>(L"MachineIndex", machine);
        ff.Set<int32_t>(L"TransitionIndex", t);
        if (!Call(anim, ff)) return false;
        const float d = ff.Get<float>(L"ReturnValue");
        if (d > fade) fade = d;
    }
    out.inAtvState = R::ToString(nf.Get<R::FName>(L"ReturnValue")) == P::name::AnimBPKerfurAtvState;
    out.inStateSec = ef.Get<float>(L"ReturnValue");
    out.crossfadeSec = fade;
    return true;
}

bool ReadPuppetHeadLookProbe(void* puppetActor, PuppetHeadLookProbe& out) {
    out = {};
    void* comp = GetSkeletalMeshComponent(puppetActor);
    if (!comp || !R::IsLive(comp)) return false;
    // LookAt clamp, in degrees, off the puppet's own kerfur AnimInstance: one value per
    // FAnimNode_LookAt node, head and neck.
    void* anim = LiveAnimInstance(comp);
    if (anim && IsKerfurAnimBP(anim)) {
        out.headClampDeg = ReadAt<float>(anim, P::anim::kKerfurLookAt_1 + P::anim::LookAt_Clamp);
        out.neckClampDeg = ReadAt<float>(anim, P::anim::kKerfurLookAt   + P::anim::LookAt_Clamp);
        out.haveClamp = true;
        // Gate diagnostics: the node alphas say whether the look is blended out when the head
        // freezes, lookingAtPlayer is the dot-product state gate, and customLookAt says whether our
        // drive is still pinned or BlueprintUpdateAnimation reclaimed lookAt.
        out.headAlpha = ReadAt<float>(anim, P::anim::kKerfurLookAt_1 + P::anim::SkelCtl_Alpha);
        out.neckAlpha = ReadAt<float>(anim, P::anim::kKerfurLookAt   + P::anim::SkelCtl_Alpha);
        out.lookingAtPlayer = ReadAt<bool>(anim, ue_wrap::reflected_offset::AnimBP_kerfur_lookingAtPlayer());
        out.customLookAt    = ReadAt<bool>(anim, ue_wrap::reflected_offset::AnimBP_kerfur_customLookAt());
        out.haveGates = true;
    }
    // Resolved world rotation of the head and neck bones: the twist actually rendered.
    ue_wrap::FRotator hr{}, nr{};
    if (E::GetBoneWorldRotationByName(comp, L"head", hr)) {
        out.headWorldYaw = hr.Yaw; out.headWorldPitch = hr.Pitch; out.haveHead = true;
    }
    if (E::GetBoneWorldRotationByName(comp, L"neck", nr)) {
        out.neckWorldYaw = nr.Yaw; out.haveNeck = true;
    }
    return out.haveClamp || out.haveHead;
}

bool HeadLookOffDeg(void* puppetActor, const FVector& worldTarget, float& outDeg) {
    void* const comp = GetSkeletalMeshComponent(puppetActor);
    if (!comp || !R::IsLive(comp) || !IsKerfurAnimBP(LiveAnimInstance(comp))) return false;
    FVector at{};
    FRotator r{};
    if (!E::GetBoneWorldLocationByName(comp, L"head", at) || !E::GetBoneWorldRotationByName(comp, L"head", r)) return false;
    constexpr float kRad = 0.01745329252f;
    const float sp = std::sin(r.Pitch * kRad), cp = std::cos(r.Pitch * kRad), sy = std::sin(r.Yaw * kRad),
                cy = std::cos(r.Yaw * kRad), sr = std::sin(r.Roll * kRad), cr = std::cos(r.Roll * kRad);
    const FVector up{-(cr * sp * cy + sr * sy), cy * sr - cr * sp * sy, cr * cp};
    const FVector to{worldTarget.X - at.X, worldTarget.Y - at.Y, worldTarget.Z - at.Z};
    const float len = std::sqrt(to.X * to.X + to.Y * to.Y + to.Z * to.Z);
    if (!(len > 0.f)) return false;
    const float dot = (up.X * to.X + up.Y * to.Y + up.Z * to.Z) / len;
    outDeg = std::acos(dot > 1.f ? 1.f : dot < -1.f ? -1.f : dot) / kRad;
    return true;
}

bool ReadKerfurLookAt(void* npcActor, FVector& outWorldTarget) {
    return ReadLookAtOnAnim(NpcBodyAnimInstance(npcActor), outWorldTarget);
}

void DriveKerfurLookAt(void* npcActor, const FVector& worldTarget) {
    WriteLookAtOnAnim(NpcBodyAnimInstance(npcActor), worldTarget);
}

bool ReadKerfurBodyYaw(void* npcActor, float& outYaw) {
    // The kerfur actor BP aims the visible body by rotating the mesh's world rotation, decoupled
    // from the actor root, per peer toward the local player. Read the resolved mesh world yaw on
    // the host so the mirror can reproduce it. Kerfur-family only.
    void* mesh = NpcBodyMesh(npcActor);
    if (!mesh || !IsKerfurAnimBP(LiveAnimInstance(mesh))) return false;
    outYaw = ue_wrap::engine::GetComponentWorldRotation(mesh).Yaw;
    return true;
}

void DriveKerfurBodyYaw(void* npcActor, float yaw) {
    // Drive a mirror kerfur's body facing by setting the mesh's world rotation to the streamed
    // yaw. The mirror's actor tick is off, so the BP's per-tick mesh rotation never runs there and
    // cannot clobber this. Must be called AFTER SetActorRotation: moving the actor root re-bases
    // this child mesh's world transform.
    void* mesh = NpcBodyMesh(npcActor);
    if (!mesh || !IsKerfurAnimBP(LiveAnimInstance(mesh))) return;
    ue_wrap::engine::SetComponentWorldRotation(mesh, ue_wrap::FRotator{0.f, yaw, 0.f});
}

// UMovementComponent::Velocity. The offset is hardcoded here rather than promoted into sdk_profile.h so that every raw
// memory access stays inside ue_wrap; coop/ callers see only the typed API.
static constexpr size_t kUMovementComponent_Velocity = 0xC4;

namespace {

// The character's CharacterMovement component, live, or null (a dead actor, a missing or dying component): the one
// read every CMC accessor below goes through.
void* LiveCmc(void* actor) {
    if (!actor || !R::IsLive(actor)) return nullptr;
    void* cmc = ReadPtr(actor, P::off::ACharacter_CharacterMovement);
    return (cmc && R::IsLive(cmc)) ? cmc : nullptr;
}

}  // namespace

void DriveCharacterMovement(void* puppetActor,
                            const FVector& worldVelocity,
                            bool inAir) {
    void* cmc = LiveCmc(puppetActor);
    if (!cmc) return;
    WriteAt<FVector>(cmc, kUMovementComponent_Velocity, worldVelocity);
    const uint8_t mm = inAir ? P::off::kMOVE_Falling : uint8_t{1};  // MOVE_Walking
    WriteAt<uint8_t>(cmc, P::off::UCharacterMovement_MovementMode, mm);
}

void DriveSprintWalkSpeed(void* puppetActor, bool sprinting) {
    void* cmc = LiveCmc(puppetActor);
    if (!cmc) return;
    // MaxWalkSpeed, for footstep-loudness parity. lib_C::step scales the step sound by
    // clamp(CMC.MaxWalkSpeed / speedVolume, 0.5, 2) with speedVolume defaulting to 400 -- it reads
    // the SETTING, not Velocity. A parked puppet CMC never runs mainPlayer's updateSpeed, so
    // without this write a sprinting remote sounds walk-quiet. Mirror the native knob: the class
    // default while walking, doubled while sprinting, as updateSpeed does (its further agility
    // lerp, up to a quarter more, is deliberately skipped).
    // Player puppets only. It is a separate function rather than a DriveCharacterMovement
    // parameter because npc_pose_drive shares that drive, and an NPC's MaxWalkSpeed must be
    // neither captured as nor overwritten with the mainPlayer class default. The default is
    // latched from the first player puppet CMC, where updateSpeed has never run.
    constexpr size_t kCMC_MaxWalkSpeed = 0x18C;
    static float sDefaultMaxWalk = 0.f;
    if (sDefaultMaxWalk <= 0.f) sDefaultMaxWalk = ReadAt<float>(cmc, kCMC_MaxWalkSpeed);
    if (sDefaultMaxWalk > 0.f) {
        WriteAt<float>(cmc, kCMC_MaxWalkSpeed,
                       sprinting ? sDefaultMaxWalk * 2.f : sDefaultMaxWalk);
    }
}

bool ReadCharacterIsFalling(void* actor) {
    void* cmc = LiveCmc(actor);
    if (!cmc) return false;
    const uint8_t mode = ReadAt<uint8_t>(cmc, P::off::UCharacterMovement_MovementMode);
    return mode == P::off::kMOVE_Falling;
}

bool ReadCharacterIsCrouched(void* actor) {
    if (!actor || !R::IsLive(actor)) return false;
    static int32_t sOff = -2;
    static uint8_t sMask = 0;
    if (sOff == -2 && !R::FindBoolProperty(R::ClassOf(actor), L"bIsCrouched", sOff, sMask)) sOff = -1;
    return sOff >= 0 && (static_cast<const uint8_t*>(actor)[sOff] & sMask) != 0;
}

float ReadCharacterCrouchedHalfHeight(void* actor) {
    void* cmc = LiveCmc(actor);
    if (!cmc) return 0.f;
    static int32_t sOff = -2;
    if (sOff == -2) sOff = R::FindPropertyOffset(R::ClassOf(cmc), L"CrouchedHalfHeight");
    return sOff >= 0 ? ReadAt<float>(cmc, sOff) : 0.f;
}

bool ReadCharacterIsWalking(void* actor, bool& walking) {
    void* cmc = LiveCmc(actor);
    if (!cmc) return false;
    walking = ReadAt<uint8_t>(cmc, P::off::UCharacterMovement_MovementMode) == P::off::kMOVE_Walking;
    return true;
}

bool ReadCharacterMovement(void* actor, uint8_t& mode, FVector& velocity) {
    void* cmc = LiveCmc(actor);
    if (!cmc) return false;
    mode = ReadAt<uint8_t>(cmc, P::off::UCharacterMovement_MovementMode);
    velocity = ReadAt<FVector>(cmc, kUMovementComponent_Velocity);
    return true;
}

bool ReadCharacterMaxStepHeight(void* actor, float& out) {
    void* cmc = LiveCmc(actor);
    if (!cmc) return false;
    static R::InstanceOffset sOff(L"MaxStepHeight");
    const int32_t off = sOff.Of(cmc);
    if (off < 0) return false;
    out = ReadAt<float>(cmc, static_cast<size_t>(off));
    return true;
}

void DisableCharacterTicks(void* actor) {
    if (!actor || !R::IsLive(actor)) return;
    DisableMovementTick(actor);
    // Actor tick off, to suppress the BP ReceiveTick graph -- for an NPC mirror, that graph is its
    // AI state machine. The AnimBP still ticks on the mesh, so it reads our per-tick CMC velocity
    // write.
    E::SetActorTickEnabled(actor, false);
}

void DisableMovementTick(void* actor) {
    // CMC tick off, to stop gravity and velocity integration so the networked SetActorLocation
    // drive is authoritative; we own CMC velocity and movement mode. A mirror can be an actor that is no
    // Character (a creature on the prop lanes), which has no CMC at that offset.
    if (void* cmc = E::GetCharacterMovementComponent(actor)) E::SetComponentTickEnabled(cmc, false);
}

bool SetBurningFlame(void* mainPlayerActor, bool on) {
    if (!mainPlayerActor || !R::IsLive(mainPlayerActor)) return false;
    static void* sCls = nullptr;
    static int32_t sOffEffect = -1;
    void* const cls = R::ClassOf(mainPlayerActor);
    if (cls != sCls) { sCls = cls; sOffEffect = R::FindPropertyOffset(cls, L"burningEffect"); }
    if (sOffEffect < 0) return false;
    void* const effect = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(mainPlayerActor) + sOffEffect);
    if (!effect || !R::IsLive(effect)) return false;
    return component_calls::SetActive(effect, on, /*reset=*/false);
}

}  // namespace ue_wrap::puppet

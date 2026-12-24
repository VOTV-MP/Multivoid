// ue_wrap/actors/fossilhound.cpp -- see ue_wrap/actors/fossilhound.h.

#include "ue_wrap/actors/fossilhound.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_audio.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace ue_wrap::fossilhound {
namespace {

namespace P = profile;
namespace R = reflection;

constexpr const wchar_t* kAnimClass = L"fossilhound_Skeleton_AnimBlueprint_C";

R::InstanceOffset g_springArm{L"SpringArm"};
R::InstanceOffset g_anim{L"anim"};
R::InstanceOffset g_owner{L"owner"};  // on the AnimBP: the creature whose velocity it reads

// EAttachmentRule::KeepRelative, which BeginPlay passes for all three rules.
constexpr uint8_t kKeepRelative = 0;

// A live object in the pointer slot `off` bytes into `base`, or null.
void* LiveAt(void* base, size_t off) {
    void* p = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(base) + off);
    return (p && R::IsLive(p)) ? p : nullptr;
}

// Says a step failed, once per step for this hound's class (keyed by the class's name, which a world change does
// not move). False, so a step's failure reads `ok = Failed(...)`.
bool Failed(void* hound, const char* step) {
    struct Seen {
        R::FName    cls;
        const char* step;
    };
    static Seen seen[8];
    static int count = 0;
    const R::FName& name = R::NameOf(R::ClassOf(hound));
    for (int i = 0; i < count; ++i)
        if (seen[i].cls.ComparisonIndex == name.ComparisonIndex && seen[i].cls.Number == name.Number &&
            std::strcmp(seen[i].step, step) == 0)
            return false;
    if (count < 8) seen[count++] = Seen{name, step};
    UE_LOGW("fossilhound: %ls mirror presentation step '%s' did not run", R::ClassNameOf(hound).c_str(), step);
    return false;
}

// Mesh->K2_AttachToComponent(SpringArm, None, KeepRelative x3, true).
bool AttachMesh(void* hound, void* mesh) {
    const int32_t off = g_springArm.Of(hound);
    void* arm = off >= 0 ? LiveAt(hound, static_cast<size_t>(off)) : nullptr;
    void* fn = arm ? R::FindDispatchFunctionCached(R::ClassOf(mesh), L"K2_AttachToComponent") : nullptr;
    ParamFrame f(fn);
    if (!fn || !f.valid()) return false;
    const R::FName none{};
    f.Set<void*>(L"Parent", arm);
    f.SetRaw(L"SocketName", &none, sizeof(none));
    f.Set<uint8_t>(L"LocationRule", kKeepRelative);
    f.Set<uint8_t>(L"RotationRule", kKeepRelative);
    f.Set<uint8_t>(L"ScaleRule", kKeepRelative);
    f.Set<bool>(L"bWeldSimulatedBodies", true);
    return Call(mesh, f);
}

// this.anim = the mesh's animation instance, this.anim.owner = this, when that instance is the class's AnimBP.
// A mesh with another animation blueprint is the game's own failed cast: nothing to write.
bool WriteAnim(void* hound, void* mesh) {
    void* anim = LiveAt(mesh, P::off::USkeletalMesh_AnimScriptInstance);
    void* base = object_index::ClassByName(kAnimClass);
    void* animCls = anim ? R::ClassOf(anim) : nullptr;
    if (!animCls || !base || !R::IsDescendantOfAny(animCls, &base, 1)) return true;
    const int32_t animOff = g_anim.Of(hound);
    const int32_t ownerOff = g_owner.Of(anim);
    if (animOff < 0 || ownerOff < 0) return false;
    *reinterpret_cast<void**>(static_cast<uint8_t*>(hound) + animOff) = anim;
    *reinterpret_cast<void**>(static_cast<uint8_t*>(anim) + ownerOff) = hound;
    return true;
}

// ExecuteUbergraph_fossilhound(EntryPoint = kPerViewerEntry). The function and its EntryPoint parameter resolve,
// or the call is not made.
bool EnterPerViewerLoop(void* hound) {
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(hound), L"ExecuteUbergraph_fossilhound");
    if (!fn || R::FindParamOffset(fn, L"EntryPoint") < 0) return false;
    ParamFrame f(fn);
    return f.valid() && f.Set<int32_t>(L"EntryPoint", kPerViewerEntry) && Call(hound, f);
}

// The hound's mesh when `actor` is a fossilhound_C or a descendant, else null. The class chain is compared by name (the
// name resolved once), so no class is looked up per call and an unloaded class is
// never held: the host asks this for every NPC on every pose send.
void* HoundMesh(void* actor) {
    if (!actor || !R::IsLive(actor)) return nullptr;
    static const R::FName sName = fname_utils::StringToFName(P::name::NpcClass_Fossilhound);   // NAME_None never matches a class
    int hops = 0;
    for (void* cls = R::ClassOf(actor); cls && hops < 16; cls = R::SuperStructOf(cls), ++hops) {
        const R::FName& n = R::NameOf(cls);
        if (n.ComparisonIndex == sName.ComparisonIndex && n.Number == sName.Number)
            return LiveAt(actor, P::off::ACharacter_Mesh);
    }
    return nullptr;
}

}  // namespace

bool IsHound(void* actor) { return HoundMesh(actor) != nullptr; }

bool PlayHitSound(void* worldContext, const FVector& at) {
    static CachedObjRef s_cue, s_att;
    if (!s_cue.Alive()) s_cue.Set(R::FindObject(L"impact_rock_Cue", L"SoundCue"));
    if (!s_att.Alive()) s_att.Set(R::FindObject(L"att_default", L"SoundAttenuation"));
    void* const cue = s_cue.Get();
    void* const att = s_att.Get();
    if (!worldContext || !cue || !att) return false;
    engine::PlaySoundAtLocation(worldContext, cue, at, att, 1.f, 1.5f);
    return true;
}

bool ReadBodyYaw(void* actor, float& outYaw) {
    void* mesh = HoundMesh(actor);
    if (!mesh) return false;
    outYaw = engine::GetComponentWorldRotation(mesh).Yaw;
    return true;
}

void DriveBodyYaw(void* actor, float yaw) {
    if (void* mesh = HoundMesh(actor)) engine::SetComponentWorldRotation(mesh, FRotator{0.f, yaw, 0.f});
}

void* SpringArm(void* hound) {
    if (!hound || !R::IsLive(hound)) return nullptr;
    const int32_t off = g_springArm.Of(hound);
    return off >= 0 ? LiveAt(hound, static_cast<size_t>(off)) : nullptr;
}

bool ApplyBeginPlayPresentation(void* hound, bool ownBeginPlayRan) {
    if (!hound || !R::IsLive(hound)) return false;
    bool ok = true;
    void* mesh = LiveAt(hound, P::off::ACharacter_Mesh);
    if (!mesh) {
        ok = Failed(hound, "mesh");
    } else {
        if (!AttachMesh(hound, mesh)) ok = Failed(hound, "attach");
        if (!WriteAnim(hound, mesh)) ok = Failed(hound, "anim");
    }
    if (ownBeginPlayRan) {
        static bool sSaid = false;
        if (!sSaid) {
            sSaid = true;
            UE_LOGI("fossilhound: %ls's own BeginPlay already started the per-viewer loop -- not entered again",
                    R::ClassNameOf(hound).c_str());
        }
    } else if (!EnterPerViewerLoop(hound)) {
        ok = Failed(hound, "per-viewer loop");
    }
    return ok;
}

}  // namespace ue_wrap::fossilhound

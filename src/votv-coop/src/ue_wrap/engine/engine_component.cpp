// ue_wrap/engine/engine_component.cpp -- Scene/Actor component operations.
//
// Public API lives in ue_wrap/engine/engine.h; this TU implements the component-related functions
// in `namespace ue_wrap::engine`.

#include "ue_wrap/engine/engine.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"

#include <cstdint>

namespace ue_wrap::engine {
namespace {

namespace P = profile;
namespace R = reflection;

void* g_sceneCompClass = nullptr;
void* g_setVisFn = nullptr;
void* g_setHiddenFn = nullptr;
void* g_getCompLocFn = nullptr;

void* SceneCompClass() {
    if (!g_sceneCompClass) g_sceneCompClass = R::FindClass(P::name::SceneComponentClass);
    return g_sceneCompClass;
}

bool ResolveCompVis() {
    if (SceneCompClass()) {
        if (!g_setVisFn) g_setVisFn = R::FindFunction(g_sceneCompClass, P::name::SetVisibilityFn);
        if (!g_setHiddenFn) g_setHiddenFn = R::FindFunction(g_sceneCompClass, P::name::SetHiddenInGameFn);
    }
    return g_sceneCompClass && g_setVisFn && g_setHiddenFn;
}

void* g_actorCompClass = nullptr;
void* g_destroyCompFn = nullptr;

bool ResolveDestroy() {
    if (!g_actorCompClass) g_actorCompClass = R::FindClass(P::name::ActorComponentClass);
    if (g_actorCompClass && !g_destroyCompFn)
        g_destroyCompFn = R::FindFunction(g_actorCompClass, P::name::DestroyComponentFn);
    return g_destroyCompFn != nullptr;
}

void* g_skinnedMeshClass = nullptr;   // owns SetSkeletalMesh
void* g_skeletalMeshClass = nullptr;  // owns SetAnimClass
void* g_setSkeletalMeshFn = nullptr;
void* g_setAnimClassFn = nullptr;

bool ResolveMeshFns() {
    if (!g_skinnedMeshClass) g_skinnedMeshClass = R::FindClass(P::name::SkinnedMeshComponentClass);
    if (g_skinnedMeshClass && !g_setSkeletalMeshFn)
        g_setSkeletalMeshFn = R::FindFunction(g_skinnedMeshClass, P::name::SetSkeletalMeshFn);
    if (!g_skeletalMeshClass) g_skeletalMeshClass = R::FindClass(P::name::SkeletalMeshComponentClass);
    if (g_skeletalMeshClass && !g_setAnimClassFn)
        g_setAnimClassFn = R::FindFunction(g_skeletalMeshClass, P::name::SetAnimClassFn);
    return g_setSkeletalMeshFn && g_setAnimClassFn;
}

void* g_midPrimCompClass = nullptr;   // UPrimitiveComponent (owns CreateDynamicMaterialInstance)
void* g_createMidFn = nullptr;
void* g_midClass = nullptr;           // UMaterialInstanceDynamic (owns the parameter setters)
void* g_setTexParamFn = nullptr;
void* g_setScalarParamFn = nullptr;

// The two parameter setters share the class lookup, so a caller that needs only the scalar does
// not pay for a second GUObjectArray walk. Every pointer is resolved once and cached.
bool ResolveMidFns() {
    if (!g_midPrimCompClass) g_midPrimCompClass = R::FindClass(L"PrimitiveComponent");
    if (g_midPrimCompClass && !g_createMidFn)
        g_createMidFn = R::FindFunction(g_midPrimCompClass, L"CreateDynamicMaterialInstance");
    if (!g_midClass) g_midClass = R::FindClass(L"MaterialInstanceDynamic");
    if (g_midClass && !g_setTexParamFn)
        g_setTexParamFn = R::FindFunction(g_midClass, L"SetTextureParameterValue");
    if (g_midClass && !g_setScalarParamFn)
        g_setScalarParamFn = R::FindFunction(g_midClass, L"SetScalarParameterValue");
    return g_createMidFn && g_setTexParamFn;
}

// Split out because a scalar caller needs neither CreateDynamicMaterialInstance nor the texture
// setter, and must not be refused when one of those is missing.
bool ResolveMidScalarFn() {
    if (!g_midClass) g_midClass = R::FindClass(L"MaterialInstanceDynamic");
    if (g_midClass && !g_setScalarParamFn)
        g_setScalarParamFn = R::FindFunction(g_midClass, L"SetScalarParameterValue");
    return g_setScalarParamFn != nullptr;
}

void* g_getScalarParamFn = nullptr;

bool ResolveMidGetScalarFn() {
    if (!g_midClass) g_midClass = R::FindClass(L"MaterialInstanceDynamic");
    if (g_midClass && !g_getScalarParamFn)
        g_getScalarParamFn = R::FindFunction(g_midClass, L"K2_GetScalarParameterValue");
    return g_getScalarParamFn != nullptr;
}

void* g_staticMeshCompClass = nullptr;  // owns SetStaticMesh
void* g_setStaticMeshFn = nullptr;

bool ResolveStaticMeshFn() {
    if (!g_staticMeshCompClass)
        g_staticMeshCompClass = R::FindClass(P::name::StaticMeshComponentClass);
    if (g_staticMeshCompClass && !g_setStaticMeshFn)
        g_setStaticMeshFn = R::FindFunction(g_staticMeshCompClass, P::name::SetStaticMeshFn);
    return g_setStaticMeshFn != nullptr;
}

void* g_sceneCompMobCls = nullptr;   // owns SetMobility (USceneComponent)
void* g_setMobilityFn = nullptr;

bool ResolveSetMobilityFn() {
    if (!g_sceneCompMobCls) g_sceneCompMobCls = R::FindClass(L"SceneComponent");
    if (g_sceneCompMobCls && !g_setMobilityFn)
        g_setMobilityFn = R::FindFunction(g_sceneCompMobCls, L"SetMobility");
    return g_setMobilityFn != nullptr;
}

void* g_primCompClass = nullptr;     // owns SetMaterial (UPrimitiveComponent)
void* g_setMaterialFn = nullptr;

bool ResolveSetMaterialFn() {
    if (!g_primCompClass) g_primCompClass = R::FindClass(L"PrimitiveComponent");
    if (g_primCompClass && !g_setMaterialFn)
        g_setMaterialFn = R::FindFunction(g_primCompClass, L"SetMaterial");
    return g_setMaterialFn != nullptr;
}

}  // namespace

bool TryGetComponentLocation(void* component, FVector& out) {
    out = FVector{};
    if (!component || !SceneCompClass()) return false;
    if (!g_getCompLocFn) g_getCompLocFn = R::FindFunction(g_sceneCompClass, P::name::GetComponentLocationFn);
    if (!g_getCompLocFn) return false;
    ParamFrame f(g_getCompLocFn);
    if (!Call(component, f)) return false;
    if (!f.GetRaw(L"ReturnValue", &out, static_cast<int32_t>(sizeof(out)))) {
        out = FVector{};
        return false;
    }
    return true;
}

bool TryGetComponentWorldScale(void* component, FVector& out) {
    out = FVector{1.f, 1.f, 1.f};
    if (!component || !SceneCompClass()) return false;
    static void* fn = nullptr;
    if (!fn) fn = R::FindFunction(g_sceneCompClass, P::name::GetComponentScaleFn);
    if (!fn) return false;
    ParamFrame f(fn);
    if (!Call(component, f)) return false;
    if (!f.GetRaw(L"ReturnValue", &out, static_cast<int32_t>(sizeof(out)))) {
        out = FVector{1.f, 1.f, 1.f};
        return false;
    }
    return true;
}

FVector GetComponentLocation(void* component) {
    FVector loc;
    TryGetComponentLocation(component, loc);
    return loc;
}

FVector GetComponentRelativeLocation(void* component) {
    if (!component) return {};
    // Raw field read of USceneComponent::RelativeLocation, not a UFunction call, and that is
    // deliberate: K2_GetComponentLocation returns the computed WORLD transform, which composes the
    // relative location with the parent's world transform and with any transient mid-init state,
    // defeating the whole point of capturing the BP-authored static offset. The raw field carries
    // the value the BP construction script wrote.
    return *reinterpret_cast<FVector*>(
        reinterpret_cast<uint8_t*>(component) + P::off::USceneComponent_RelativeLocation);
}

bool TryGetComponentRelativeRotation(void* component, FRotator& out) {
    out = FRotator{};
    if (!component) return false;
    out = *reinterpret_cast<FRotator*>(
        reinterpret_cast<uint8_t*>(component) + P::off::USceneComponent_RelativeRotation);
    return true;
}

bool TryGetComponentRotationAbsolute(void* component, bool& out) {
    if (!component || !SceneCompClass()) return false;
    // A bitfield: the byte and the mask come from the property's own record, resolved once.
    static int32_t sOff = -2;
    static uint8_t sMask = 0;
    if (sOff == -2 && !R::FindBoolProperty(g_sceneCompClass, L"bAbsoluteRotation", sOff, sMask)) sOff = -1;
    if (sOff < 0) return false;
    out = (static_cast<const uint8_t*>(component)[sOff] & sMask) != 0;
    return true;
}


void* GetParticleSystemTemplate(void* particleSystemComponent) {
    if (!particleSystemComponent) return nullptr;
    // UParticleSystemComponent::Template is a UObjectProperty (UParticleSystem*). Resolve its
    // offset ONCE via reflection (FindPropertyOffset walks the FProperty chain). The raw pointer
    // read is safe (the component is game-thread-owned;
    // the caller polls on the game thread).
    static int32_t sTemplateOffset = -1;
    if (sTemplateOffset < 0) {
        void* pscClass = R::FindClass(L"ParticleSystemComponent");
        if (!pscClass) return nullptr;  // class not loaded yet -- caller retries next poll
        sTemplateOffset = R::FindPropertyOffset(pscClass, L"Template");
        if (sTemplateOffset < 0) {
            UE_LOGE("engine: GetParticleSystemTemplate -- 'Template' property not found on "
                    "UParticleSystemComponent (CXX dump stale?)");
            return nullptr;
        }
        UE_LOGI("engine: UParticleSystemComponent::Template offset = 0x%X", sTemplateOffset);
    }
    return *reinterpret_cast<void**>(
        reinterpret_cast<uint8_t*>(particleSystemComponent) + sTemplateOffset);
}

bool SetComponentVisible(void* component, bool visible, bool propagate) {
    if (!component || !ResolveCompVis()) {
        UE_LOGE("engine: SetComponentVisible unresolved (cls=%p setVis=%p setHidden=%p)",
                g_sceneCompClass, g_setVisFn, g_setHiddenFn);
        return false;
    }
    {
        ParamFrame f(g_setVisFn);
        f.Set<bool>(L"bNewVisibility", visible);
        f.Set<bool>(L"bPropagateToChildren", propagate);
        Call(component, f);
    }
    {
        ParamFrame f(g_setHiddenFn);
        f.Set<bool>(L"NewHidden", !visible);  // UE4.27 param is "NewHidden" (no b prefix)
        f.Set<bool>(L"bPropagateToChildren", propagate);
        Call(component, f);
    }
    return true;
}

bool IsComponentVisible(void* component) {
    if (!component || !R::IsLive(component)) return false;
    ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(component), L"IsVisible"));
    return f.valid() && Call(component, f) && f.Get<bool>(L"ReturnValue");
}

namespace {
// One flag's storage on a component class, which every subclass shares: the byte offset and bit mask
// FindBoolProperty reports, latched at the first read that finds them.
struct FlagSlot {
    bool resolved = false;
    int32_t off = -1;
    uint8_t mask = 0;
};

bool ReadFlag(FlagSlot& slot, const wchar_t* className, const wchar_t* name, void* component, bool& out) {
    if (!component || !R::IsLive(component)) return false;
    if (!slot.resolved) {
        void* cls = R::FindClass(className);
        if (!cls || !R::FindBoolProperty(cls, name, slot.off, slot.mask) || slot.off < 0) return false;
        slot.resolved = true;
    }
    out = (static_cast<const uint8_t*>(component)[slot.off] & slot.mask) != 0;
    return true;
}
}  // namespace

bool ReadComponentVisible(void* component, bool& out) {
    static FlagSlot sSlot;
    return ReadFlag(sSlot, L"SceneComponent", L"bVisible", component, out);
}

bool ReadComponentHiddenInGame(void* component, bool& out) {
    static FlagSlot sSlot;
    return ReadFlag(sSlot, L"SceneComponent", L"bHiddenInGame", component, out);
}

bool ReadComponentShadowFlags(void* component, bool& cast, bool& dynamic, bool& hidden) {
    static FlagSlot sCast, sDynamic, sHidden;
    bool c = false, d = false, h = false;
    if (!ReadFlag(sCast, L"PrimitiveComponent", L"CastShadow", component, c) ||
        !ReadFlag(sDynamic, L"PrimitiveComponent", L"bCastDynamicShadow", component, d) ||
        !ReadFlag(sHidden, L"PrimitiveComponent", L"bCastHiddenShadow", component, h))
        return false;
    cast = c;
    dynamic = d;
    hidden = h;
    return true;
}

bool SetComponentCastShadow(void* component, bool castShadow) {
    if (!component || !R::IsLive(component)) return false;
    static void* sFn = nullptr;
    if (!sFn) {
        if (void* prim = R::FindClass(L"PrimitiveComponent")) sFn = R::FindFunction(prim, L"SetCastShadow");
        if (!sFn) return false;
    }
    ParamFrame f(sFn);
    f.Set<bool>(L"NewCastShadow", castShadow);
    return Call(component, f);
}

void* CreateDynamicMaterialInstance(void* component, int32_t elementIndex, void* sourceMaterial) {
    if (!component || !ResolveMidFns()) {
        UE_LOGE("engine: CreateDynamicMaterialInstance unresolved (comp=%p fn=%p)",
                component, g_createMidFn);
        return nullptr;
    }
    ParamFrame f(g_createMidFn);
    f.Set<int32_t>(L"ElementIndex", elementIndex);
    f.Set<void*>(L"SourceMaterial", sourceMaterial);
    // A null SourceMaterial uses the slot's current material as the MID parent;
    // OptionalName stays zeroed (FName{0,0} == NAME_None).
    if (!Call(component, f)) return nullptr;
    return f.Get<void*>(L"ReturnValue");
}

bool SetTextureParameterValue(void* materialInstanceDynamic, const wchar_t* paramName, void* texture) {
    if (!materialInstanceDynamic || !texture || !ResolveMidFns()) return false;
    const R::FName pn = ue_wrap::fname_utils::StringToFName(paramName);
    ParamFrame f(g_setTexParamFn);
    f.Set<R::FName>(L"ParameterName", pn);
    f.Set<void*>(L"Value", texture);
    return Call(materialInstanceDynamic, f);
}

void* GetTextureParameterValue(void* materialInstanceDynamic, const R::FName& param) {
    static void* fn = nullptr;
    if (!materialInstanceDynamic) return nullptr;
    if (!fn) {
        if (!g_midClass) g_midClass = R::FindClass(L"MaterialInstanceDynamic");
        if (g_midClass) fn = R::FindFunction(g_midClass, L"K2_GetTextureParameterValue");
    }
    ParamFrame f(fn);
    if (!f.valid() || f.ParamOffset(L"ReturnValue") < 0) return nullptr;
    f.Set<R::FName>(L"ParameterName", param);
    if (!Call(materialInstanceDynamic, f)) return nullptr;
    return f.Get<void*>(L"ReturnValue");
}

bool SetScalarParameterValue(void* materialInstanceDynamic, const R::FName& param, float value) {
    if (!materialInstanceDynamic || !ResolveMidScalarFn()) return false;
    ParamFrame f(g_setScalarParamFn);
    if (!f.valid()) return false;
    f.Set<R::FName>(L"ParameterName", param);
    f.Set<float>(L"Value", value);
    return Call(materialInstanceDynamic, f);
}

bool SetScalarParameterValue(void* materialInstanceDynamic, const wchar_t* paramName, float value) {
    if (!paramName) return false;
    return SetScalarParameterValue(materialInstanceDynamic,
                                   ue_wrap::fname_utils::StringToFName(paramName), value);
}

bool GetScalarParameterValue(void* materialInstanceDynamic, const R::FName& param, float& out) {
    if (!materialInstanceDynamic || (param.ComparisonIndex == 0 && param.Number == 0) || !ResolveMidGetScalarFn())
        return false;
    ParamFrame f(g_getScalarParamFn);
    if (!f.valid() || f.ParamOffset(L"ReturnValue") < 0) return false;
    f.Set<R::FName>(L"ParameterName", param);
    if (!Call(materialInstanceDynamic, f)) return false;
    out = f.Get<float>(L"ReturnValue");
    return true;
}

bool GetVectorParameterValue(void* materialInstanceDynamic, const wchar_t* paramName, FLinearColor& out) {
    static void* fn = nullptr;
    if (!materialInstanceDynamic || !paramName) return false;
    if (!fn) {
        if (!g_midClass) g_midClass = R::FindClass(L"MaterialInstanceDynamic");
        if (g_midClass) fn = R::FindFunction(g_midClass, L"K2_GetVectorParameterValue");
    }
    ParamFrame f(fn);
    if (!f.valid() || f.ParamOffset(L"ReturnValue") < 0) return false;
    f.Set<R::FName>(L"ParameterName", ue_wrap::fname_utils::StringToFName(paramName));
    if (!Call(materialInstanceDynamic, f)) return false;
    out = f.Get<FLinearColor>(L"ReturnValue");
    return true;
}

bool SetVectorParameterValue(void* materialInstanceDynamic, const wchar_t* paramName, const FLinearColor& value) {
    static void* fn = nullptr;
    if (!materialInstanceDynamic || !paramName) return false;
    if (!fn) {
        if (!g_midClass) g_midClass = R::FindClass(L"MaterialInstanceDynamic");
        if (g_midClass) fn = R::FindFunction(g_midClass, L"SetVectorParameterValue");
    }
    ParamFrame f(fn);
    if (!f.valid()) return false;
    f.Set<R::FName>(L"ParameterName", ue_wrap::fname_utils::StringToFName(paramName));
    f.Set<FLinearColor>(L"Value", value);
    return Call(materialInstanceDynamic, f);
}

bool SetComponentRelativeLocation(void* sceneComponent, const FVector& location) {
    static void* fn = nullptr;
    if (!sceneComponent) return false;
    if (!fn && SceneCompClass()) fn = R::FindFunction(g_sceneCompClass, L"K2_SetRelativeLocation");
    ParamFrame f(fn);
    if (!f.valid()) return false;
    f.Set<FVector>(L"NewLocation", location);
    f.Set<bool>(L"bSweep", false);
    f.Set<bool>(L"bTeleport", true);
    return Call(sceneComponent, f);
}

bool SetComponentRelativeRotation(void* sceneComponent, const FRotator& rotation) {
    static void* fn = nullptr;
    if (!sceneComponent) return false;
    if (!fn && SceneCompClass()) fn = R::FindFunction(g_sceneCompClass, P::name::SetRelativeRotationFn);
    ParamFrame f(fn);
    if (!f.valid()) return false;
    f.Set<FRotator>(L"NewRotation", rotation);
    f.Set<bool>(L"bSweep", false);
    f.Set<bool>(L"bTeleport", true);
    return Call(sceneComponent, f);
}

bool DestroyComponent(void* component, void* contextObject) {
    if (!component || !ResolveDestroy()) {
        UE_LOGE("engine: DestroyComponent unresolved (cls=%p fn=%p)",
                g_actorCompClass, g_destroyCompFn);
        return false;
    }
    ParamFrame f(g_destroyCompFn);
    f.Set<void*>(L"Object", contextObject);  // the calling object (auth check)
    return Call(component, f);
}

bool SetAnimTickAlways(void* component) {
    if (!component) return false;
    // EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones == 0.
    reinterpret_cast<uint8_t*>(component)[P::off::USkinnedMesh_VisibilityBasedAnimTickOption] = 0;
    return true;
}

bool ReadAnimTickOption(void* component, uint8_t& out) {
    if (!component || !R::IsLive(component)) return false;
    out = reinterpret_cast<const uint8_t*>(component)[P::off::USkinnedMesh_VisibilityBasedAnimTickOption];
    return true;
}

bool SetSkeletalMesh(void* component, void* skeletalMeshAsset) {
    if (!component || !skeletalMeshAsset || !ResolveMeshFns()) {
        UE_LOGE("engine: SetSkeletalMesh unresolved (comp=%p mesh=%p fn=%p)",
                component, skeletalMeshAsset, g_setSkeletalMeshFn);
        return false;
    }
    ParamFrame f(g_setSkeletalMeshFn);
    f.Set<void*>(L"NewMesh", skeletalMeshAsset);
    f.Set<bool>(L"bReinitPose", true);
    return Call(component, f);
}

bool SetAnimClass(void* component, void* animBlueprintClass) {
    if (!component || !animBlueprintClass || !ResolveMeshFns()) {
        UE_LOGE("engine: SetAnimClass unresolved (comp=%p cls=%p fn=%p)",
                component, animBlueprintClass, g_setAnimClassFn);
        return false;
    }
    ParamFrame f(g_setAnimClassFn);
    f.Set<void*>(L"NewClass", animBlueprintClass);
    return Call(component, f);
}

bool SetStaticMesh(void* component, void* staticMeshAsset) {
    // UStaticMeshComponent::SetStaticMesh(NewMesh) -- swap the static-mesh asset
    // onto a component (the trash-proxy mirror re-skin). Recomputes the
    // component's bounds + collision body from the new mesh in the SAME call
    // (atomic on the game thread -- no window where the visual is the new mesh
    // but collision is still the old bound). Rejects null: a proxy must never go
    // invisible, so the caller resolves a fallback mesh instead. Game thread only.
    if (!component || !staticMeshAsset || !ResolveStaticMeshFn()) {
        UE_LOGE("engine: SetStaticMesh unresolved (comp=%p mesh=%p fn=%p)",
                component, staticMeshAsset, g_setStaticMeshFn);
        return false;
    }
    ParamFrame f(g_setStaticMeshFn);
    f.Set<void*>(L"NewMesh", staticMeshAsset);
    return Call(component, f);
}

bool ClearStaticMesh(void* component) {
    // The same call with no mesh, which UE reads as "show nothing". Its own verb because the guard
    // above refuses null on purpose, and a caller that means "empty" must not have to defeat a
    // guard that exists for a different caller.
    if (!component || !ResolveStaticMeshFn()) {
        UE_LOGE("engine: ClearStaticMesh unresolved (comp=%p fn=%p)", component,
                g_setStaticMeshFn);
        return false;
    }
    ParamFrame f(g_setStaticMeshFn);
    f.Set<void*>(L"NewMesh", nullptr);
    return Call(component, f);
}

bool ReadStaticMesh(void* component, void*& mesh) {
    mesh = nullptr;
    if (!component || !R::IsLive(component) || !ResolveStaticMeshFn() ||
        !R::IsDescendantOfAny(R::ClassOf(component), &g_staticMeshCompClass, 1))
        return false;
    static int32_t s_off = -1;  // the engine's, the same for every static mesh component
    if (s_off < 0) s_off = R::FindPropertyOffset(g_staticMeshCompClass, L"StaticMesh");
    if (s_off < 0) return false;
    mesh = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(component) + s_off);
    return true;
}

bool SetComponentMobility(void* component, uint8_t mobility) {
    // USceneComponent::SetMobility(NewMobility). Movable (2) re-registers the render state so a
    // runtime SetStaticMesh + SetActorLocation actually apply (a Static component no-ops both).
    if (!component || !ResolveSetMobilityFn()) {
        UE_LOGE("engine: SetComponentMobility unresolved (comp=%p fn=%p)", component, g_setMobilityFn);
        return false;
    }
    ParamFrame f(g_setMobilityFn);
    f.Set<uint8_t>(L"NewMobility", mobility);
    return Call(component, f);
}

bool SetComponentMaterial(void* component, int32_t elementIndex, void* material) {
    // UPrimitiveComponent::SetMaterial(ElementIndex, Material). `material` may be null:
    // SetMaterial(0, null) reverts the slot to the mesh asset's default material (the
    // proxy uses this to clear a stale clump override when re-skinning back to a pile).
    // Resolved on PrimitiveComponent (the BlueprintCallable lives there); dispatched on
    // the StaticMeshComponent instance works -- ProcessEvent keys on the function object.
    if (!component || !ResolveSetMaterialFn()) {
        UE_LOGE("engine: SetComponentMaterial unresolved (comp=%p fn=%p)", component, g_setMaterialFn);
        return false;
    }
    ParamFrame f(g_setMaterialFn);
    f.Set<int32_t>(L"ElementIndex", elementIndex);
    f.Set<void*>(L"Material", material);
    return Call(component, f);
}


void* GetCharacterMovementComponent(void* characterPawn) {
    // ACharacter::CharacterMovement at its native offset: one field read, on any Character subclass.
    static void* sCharacterClass = nullptr;  // native, RF_Native: never collected
    if (!sCharacterClass) sCharacterClass = R::FindClass(L"Character");
    if (!characterPawn || !R::IsLive(characterPawn) || !sCharacterClass ||
        !R::IsDescendantOfAny(R::ClassOf(characterPawn), &sCharacterClass, 1))
        return nullptr;
    void* cmc = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(characterPawn) +
                                               P::off::ACharacter_CharacterMovement);
    return (cmc && R::IsLive(cmc)) ? cmc : nullptr;
}

bool SetCharacterGravityScale(void* characterPawn, float scale) {
    void* const cmc = GetCharacterMovementComponent(characterPawn);
    if (!cmc) return false;
    static R::InstanceOffset sOff(L"GravityScale");
    const int32_t off = sOff.Of(cmc);
    if (off < 0) return false;
    *reinterpret_cast<float*>(static_cast<uint8_t*>(cmc) + off) = scale;
    return true;
}

bool ReadCharacterGravityScale(void* characterPawn, float& out) {
    void* const cmc = GetCharacterMovementComponent(characterPawn);
    if (!cmc) return false;
    static R::InstanceOffset sOff(L"GravityScale");
    const int32_t off = sOff.Of(cmc);
    if (off < 0) return false;
    out = *reinterpret_cast<const float*>(static_cast<const uint8_t*>(cmc) + off);
    return true;
}

void* GetStaticMeshComponent(void* actor) {
    // The UStaticMeshComponent subobject of `actor` (an AStaticMeshActor's root,
    // or any actor that owns one). Reflection child-walk -- no UFunction. Used to
    // reach the host-authoritative trash proxy's mesh component (SetStaticMesh /
    // collision). Game thread.
    if (!actor) return nullptr;
    for (const auto& c : R::ChildObjectsOf(actor)) {
        if (c.className == L"StaticMeshComponent") {
            return c.object;
        }
    }
    return nullptr;
}

bool SetComponentTickEnabled(void* component, bool enabled) {
    if (!component) return false;
    static void* sFn = nullptr;
    if (!sFn) {
        void* acc = R::FindClass(P::name::ActorComponentClass);
        if (acc) sFn = R::FindFunction(acc, P::name::SetComponentTickEnabledFn);
    }
    if (!sFn) return false;
    ParamFrame f(sFn);
    f.Set<bool>(L"bEnabled", enabled);
    return Call(component, f);
}

bool SetTickableWhenPaused(void* component, bool tickable) {
    if (!component || !R::IsLive(component)) return false;
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(component), P::name::SetTickableWhenPausedFn);
    if (!fn) return false;
    ParamFrame f(fn);
    return f.Set<bool>(L"bTickableWhenPaused", tickable) && Call(component, f);
}

bool IsComponentTickEnabled(void* component) {
    if (!component || !R::IsLive(component)) return false;
    static void* sFn = nullptr;
    if (!sFn) {
        void* acc = R::FindClass(P::name::ActorComponentClass);
        if (acc) sFn = R::FindFunction(acc, P::name::IsComponentTickEnabledFn);
    }
    if (!sFn) return false;
    ParamFrame f(sFn);
    return Call(component, f) && f.Get<bool>(L"ReturnValue");
}

bool PlayAudioComponent(void* audio) {
    if (!audio || !R::IsLive(audio)) return false;
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(audio), L"Play");
    ParamFrame f(fn);
    return fn && f.valid() && f.Set<float>(L"StartTime", 0.f) && Call(audio, f);
}

bool IsAudioComponentPlaying(void* audio) {
    if (!audio || !R::IsLive(audio)) return false;
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(audio), L"IsPlaying");
    ParamFrame f(fn);
    return fn && f.valid() && Call(audio, f) && f.Get<bool>(L"ReturnValue");
}

bool IsOverlappingActor(void* component, void* actor) {
    if (!component || !actor || !R::IsLive(component) || !R::IsLive(actor)) return false;
    // IsOverlappingActor is UPrimitiveComponent's; the dispatch cache climbs to it.
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(component), L"IsOverlappingActor");
    ParamFrame f(fn);
    return fn && f.valid() && f.Set<void*>(L"Other", actor) && Call(component, f) && f.Get<bool>(L"ReturnValue");
}

bool TryGetComponentBounds(void* component, FVector& outOrigin, FVector& outBoxExtent) {
    if (!component || !R::IsLive(component)) return false;
    void* const ksl = R::FindClassDefaultObject(P::name::KismetSystemLibraryClass);
    void* const fn = ksl ? R::FindDispatchFunctionCached(R::ClassOf(ksl), L"GetComponentBounds") : nullptr;
    ParamFrame f(fn);
    if (!fn || !f.valid() || !f.Set<void*>(L"Component", component) || !Call(ksl, f)) return false;
    outOrigin = f.Get<FVector>(L"Origin");
    outBoxExtent = f.Get<FVector>(L"BoxExtent");
    return true;
}

bool TryGetScaledBoxExtent(void* box, FVector& outHalfExtent) {
    if (!box || !R::IsLive(box)) return false;
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(box), L"GetScaledBoxExtent");
    ParamFrame f(fn);
    if (!fn || !f.valid() || !Call(box, f)) return false;
    outHalfExtent = f.Get<FVector>(L"ReturnValue");
    return true;
}

bool SetComponentWorldLocationAndRotation(void* component, const FVector& location, const FRotator& rotation) {
    if (!component || !R::IsLive(component)) return false;
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(component), P::name::SetWorldLocationAndRotationFn);
    ParamFrame f(fn);
    if (!fn || !f.valid() || !f.SetRaw(L"NewLocation", &location, sizeof(location)) || !f.SetRaw(L"NewRotation", &rotation, sizeof(rotation)))
        return false;
    f.Set<bool>(L"bSweep", false);
    f.Set<bool>(L"bTeleport", true);
    return Call(component, f);
}

}  // namespace ue_wrap::engine

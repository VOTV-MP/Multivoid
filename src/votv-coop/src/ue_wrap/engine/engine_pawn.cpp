// ue_wrap/engine/engine_pawn.cpp -- Pawn / Controller / Camera operations.
//
// Public API lives in ue_wrap/engine/engine.h; this TU implements the
// pawn/controller/camera-related functions in `namespace ue_wrap::engine`.
//
// Covers:
//   - APawn: GetController, MakePawnInert
//   - AController: GetControlRotation, SetControlRotation (direct field write)
//   - APlayerController: AddYawInput, SetViewTargetWithBlend, SetLockedFov
//   - APlayerCameraManager: GetCameraLocation, GetCameraRotation
//
// The actor/component/widget functions live in their respective TUs.

#include "ue_wrap/engine/engine.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/world/world_singleton.h"
#include "ue_wrap/core/sdk_profile.h"

#include <cstdint>

namespace ue_wrap::engine {
namespace {

namespace P = profile;
namespace R = reflection;

// Pawn UFunction cache. ResolvePawnFns lazily resolves on first call.
void* g_pawnClass = nullptr;
void* g_getControllerFn = nullptr;
void* g_getLastInputFn = nullptr;

bool ResolvePawnFns() {
    if (!g_pawnClass) g_pawnClass = R::FindClass(P::name::PawnClassName);
    if (g_pawnClass) {
        if (!g_getControllerFn) g_getControllerFn = R::FindFunction(g_pawnClass, P::name::GetControllerFn);
    }
    return g_getControllerFn != nullptr;
}

// Controller + camera caches.
void* g_controllerClass = nullptr;
void* g_getControlRotFn = nullptr;
void* g_setControlRotFn = nullptr;
void* g_pcClass = nullptr;
void* g_setViewTargetFn = nullptr;
void* g_addYawInputFn = nullptr;
void* g_camMgrClass = nullptr;
void* g_getCamLocFn = nullptr;
void* g_getCamRotFn = nullptr;
void* g_getFovFn = nullptr;

bool ResolveCamMgrFns() {
    if (!g_camMgrClass) g_camMgrClass = R::FindClass(P::name::PlayerCameraManagerClass);
    if (g_camMgrClass) {
        if (!g_getCamLocFn) g_getCamLocFn = R::FindFunction(g_camMgrClass, P::name::GetCameraLocationFn);
        if (!g_getCamRotFn) g_getCamRotFn = R::FindFunction(g_camMgrClass, P::name::GetCameraRotationFn);
        if (!g_getFovFn) g_getFovFn = R::FindFunction(g_camMgrClass, P::name::GetFovAngleFn);
    }
    return g_getCamLocFn && g_getCamRotFn;
}

// The local player's camera manager (a puppet has no controller, so none of its own). Safe for
// per-frame callers.
void* CamMgr() { return world_singleton::Find(P::name::PlayerCameraManagerClass); }

}  // namespace

void* GetController(void* pawn) {
    if (!pawn || !ResolvePawnFns()) return nullptr;
    ParamFrame f(g_getControllerFn);
    if (!Call(pawn, f)) return nullptr;
    return f.Get<void*>(L"ReturnValue");
}

bool TryGetLastMovementInput(void* pawn, FVector& out) {
    if (!pawn || !ResolvePawnFns()) return false;
    if (!g_getLastInputFn) g_getLastInputFn = R::FindFunction(g_pawnClass, L"GetLastMovementInputVector");
    ParamFrame f(g_getLastInputFn);
    if (!f.valid() || !Call(pawn, f)) return false;
    out = f.Get<FVector>(L"ReturnValue");
    return true;
}

void SetControlRotation(void* controller, const FRotator& rot) {
    if (!controller) return;
    // The engine's setter through reflection rather than a write to the field: it is what the
    // game's own blueprints call. Resolved on the first call (Controller loads with the engine,
    // well before any controller reaches here) and asked for once: a name that does not resolve
    // will not resolve on the next call either, and the miss is said once, as an error, because a
    // per-call warning about it went unread for as long as the name was wrong.
    static bool s_asked = false;
    if (!s_asked) {
        s_asked = true;
        if (!g_controllerClass) g_controllerClass = R::FindClass(P::name::ControllerClassName);
        if (g_controllerClass)
            g_setControlRotFn = R::FindFunction(g_controllerClass, P::name::SetControlRotationFn);
        if (!g_setControlRotFn)
            UE_LOGE("engine_pawn: Controller::%ls did not resolve -- every SetControlRotation of "
                    "this process writes the field directly", P::name::SetControlRotationFn);
    }
    if (g_setControlRotFn) {
        ParamFrame f(g_setControlRotFn);
        f.Set<FRotator>(L"NewRotation", rot);
        Call(controller, f);
        return;
    }
    *reinterpret_cast<FRotator*>(reinterpret_cast<uint8_t*>(controller)
                                 + P::off::AController_ControlRotation) = rot;
}

FRotator GetControlRotation(void* controller) {
    FRotator rot;
    if (!controller) return rot;
    if (!g_controllerClass) g_controllerClass = R::FindClass(P::name::ControllerClassName);
    if (g_controllerClass && !g_getControlRotFn)
        g_getControlRotFn = R::FindFunction(g_controllerClass, P::name::GetControlRotationFn);
    if (!g_getControlRotFn) return rot;
    ParamFrame f(g_getControlRotFn);
    if (!Call(controller, f)) return rot;
    f.GetRaw(L"ReturnValue", &rot, sizeof(rot));
    return rot;
}

bool AddYawInput(void* playerController, float val) {
    if (!g_pcClass) g_pcClass = R::FindClass(P::name::PlayerControllerClassName);
    if (g_pcClass && !g_addYawInputFn) g_addYawInputFn = R::FindFunction(g_pcClass, P::name::AddYawInputFn);
    if (!playerController || !g_addYawInputFn) return false;
    ParamFrame f(g_addYawInputFn);
    return f.Set<float>(L"Val", val) && Call(playerController, f);
}

bool SetViewTargetWithBlend(void* playerController, void* newViewTarget, float blendTime) {
    if (!playerController || !newViewTarget) return false;
    if (!g_pcClass) g_pcClass = R::FindClass(P::name::PlayerControllerClassName);
    if (g_pcClass && !g_setViewTargetFn)
        g_setViewTargetFn = R::FindFunction(g_pcClass, P::name::SetViewTargetWithBlendFn);
    if (!g_setViewTargetFn) { UE_LOGE("engine: SetViewTargetWithBlend unresolved"); return false; }
    ParamFrame f(g_setViewTargetFn);
    f.Set<void*>(L"NewViewTarget", newViewTarget);
    f.Set<float>(L"BlendTime", blendTime);
    f.Set<float>(L"BlendExp", 0.f);
    f.Set<bool>(L"bLockOutgoing", false);
    return Call(playerController, f);
}

bool SetLockedFov(void* playerController, float fovDeg) {
    if (!playerController) return false;
    if (!g_pcClass) g_pcClass = R::FindClass(P::name::PlayerControllerClassName);
    static void* s_fovFn = nullptr;
    if (g_pcClass && !s_fovFn) s_fovFn = R::FindFunction(g_pcClass, L"FOV");
    if (!s_fovFn) { UE_LOGE("engine: PlayerController::FOV unresolved"); return false; }
    ParamFrame f(s_fovFn);
    f.Set<float>(L"NewFOV", fovDeg);
    return Call(playerController, f);
}

FVector GetCameraLocation() {
    FVector loc;
    if (!ResolveCamMgrFns()) return loc;
    void* mgr = CamMgr();
    if (!mgr) return loc;
    ParamFrame f(g_getCamLocFn);
    if (!Call(mgr, f)) return loc;
    f.GetRaw(L"ReturnValue", &loc, sizeof(loc));
    return loc;
}

FRotator GetCameraRotation() {
    FRotator rot;
    if (!ResolveCamMgrFns()) return rot;
    void* mgr = CamMgr();
    if (!mgr) return rot;
    ParamFrame f(g_getCamRotFn);
    if (!Call(mgr, f)) return rot;
    f.GetRaw(L"ReturnValue", &rot, sizeof(rot));
    return rot;
}

bool TryGetView(FVector& loc, float& fovDeg) {
    if (!ResolveCamMgrFns() || !g_getFovFn) return false;
    void* const mgr = CamMgr();
    if (!mgr) return false;
    ParamFrame at(g_getCamLocFn), angle(g_getFovFn);
    if (!Call(mgr, at) || !Call(mgr, angle)) return false;
    at.GetRaw(L"ReturnValue", &loc, sizeof(loc));
    fovDeg = angle.Get<float>(L"ReturnValue");
    return true;
}

bool TryGetCameraActorPose(FVector& loc, FRotator& rot) {
    loc = FVector{};
    rot = FRotator{};
    void* const mgr = CamMgr();
    return mgr && TryGetActorLocation(mgr, loc) && TryGetActorRotation(mgr, rot);
}

PawnInertResult MakePawnInert(void* deferredPawn) {
    if (!deferredPawn) return PawnInertResult::NotAPawn;
    if (!g_pawnClass) g_pawnClass = R::FindClass(P::name::PawnClassName);
    if (!g_pawnClass) {
        static bool warned = false;
        if (!warned) {
            warned = true;
            UE_LOGW("engine: MakePawnInert: the Pawn class did not resolve -- no pawn is made inert");
        }
        return PawnInertResult::Unresolved;
    }
    void* const cls = R::ClassOf(deferredPawn);
    if (!cls || !R::IsDescendantOfAny(cls, &g_pawnClass, 1)) return PawnInertResult::NotAPawn;

    // Zeroing AutoPossessPlayer keeps the pawn from grabbing a second player controller (which stole the local
    // player's input and view); zeroing AutoPossessAI keeps BeginPlay from spawning an AI controller for it. Plain
    // data fields, so direct writes.
    auto* a = reinterpret_cast<uint8_t*>(deferredPawn);
    a[P::off::APawn_AutoPossessPlayer] = 0;   // no PLAYER controller (no input/view hijack)
    a[P::off::APawn_AutoPossessAI] = 0;        // no AI controller either
    a[P::off::AActor_AutoReceiveInput] = 0;    // EAutoReceiveInput::Disabled
    a[P::off::AActor_bBlockInput] = 1;         // swallow any stray input
    // Also null the AI controller class: AutoPossessAI blocks the automatic spawn of an AI controller but not later
    // code (other blueprint systems iterating pawns and calling SpawnDefaultController) acquiring one from the class
    // default. Nulling the class closes that path.
    *reinterpret_cast<void**>(a + P::off::APawn_AIControllerClass) = nullptr;

    // One INFO line per class: the set of pawn classes a session spawns is small and fixed, so a full table
    // (past kInertLoggedCap distinct classes) stops logging and nothing else.
    constexpr size_t kInertLoggedCap = 32;
    static void* logged[kInertLoggedCap] = {};
    static size_t loggedCount = 0;
    bool seen = false;
    for (size_t i = 0; i < loggedCount && !seen; ++i) seen = (logged[i] == cls);
    if (!seen && loggedCount < kInertLoggedCap) {
        logged[loggedCount++] = cls;
        UE_LOGI("engine: MakePawnInert '%ls' -> no player possess, no AI possess, AIControllerClass=null, bBlockInput=1",
                R::ClassNameOf(deferredPawn).c_str());
    }
    return PawnInertResult::Made;
}

}  // namespace ue_wrap::engine

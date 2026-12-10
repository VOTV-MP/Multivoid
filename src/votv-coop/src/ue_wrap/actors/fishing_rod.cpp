// ue_wrap/actors/fishing_rod.cpp -- see ue_wrap/actors/fishing_rod.h.

#include "ue_wrap/actors/fishing_rod.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_physics.h"

#include <chrono>
#include <cstring>

namespace ue_wrap::fishing_rod {
namespace {
namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace P = ue_wrap::profile;

R::FName g_rodName{0, 0};
R::FName g_stringName{0, 0};
bool g_namesResolved = false;
void* g_rodClass = nullptr;
void* g_stringClass = nullptr;
int32_t g_rodString = -1, g_rodLength = -1, g_rodPlayer = -1;
int32_t g_rodBait = -1, g_rodEnd = -1, g_stringRod = -1;
int32_t g_buoy = -1, g_hook = -1, g_baitMesh = -1, g_cable = -1;
int32_t g_catched = -1, g_stringBait = -1;
void* g_setWorldPose = nullptr;
void* g_attach = nullptr;
bool g_resolved = false;
int g_attempts = 0;
uint64_t g_nextTryMs = 0;
void* g_wheelFunction = nullptr;
int32_t g_wheelOffset = -1;
void* g_mainPlayerFunction = nullptr;
int32_t g_mainPlayerOffset = -1;

uint64_t NowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

bool SameName(const R::FName& a, const R::FName& b) {
    return a.ComparisonIndex == b.ComparisonIndex && a.Number == b.Number;
}

void* ReadObject(const void* object, int32_t offset) {
    if (!object || offset < 0) return nullptr;
    return *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(object) + offset);
}

std::wstring ReadName(const void* object, int32_t offset) {
    if (!object || offset < 0) return {};
    R::FName name{};
    std::memcpy(&name, reinterpret_cast<const uint8_t*>(object) + offset, sizeof(name));
    const std::wstring value = R::ToString(name);
    return value == L"None" ? std::wstring{} : value;
}

void WriteName(void* object, int32_t offset, const std::wstring& value) {
    if (!object || offset < 0) return;
    const R::FName name = ue_wrap::fname_utils::StringToFName(value.empty() ? L"None" : value.c_str());
    std::memcpy(reinterpret_cast<uint8_t*>(object) + offset, &name, sizeof(name));
}

bool IsAName(void* actor, const R::FName& name) {
    if (!actor) return false;
    void* cls = R::ClassOf(actor);
    for (int depth = 0; depth < 16 && cls; ++depth, cls = R::SuperStructOf(cls))
        if (SameName(R::NameOf(cls), name)) return true;
    return false;
}

bool CallVoid(void* object, const wchar_t* functionName) {
    if (!object || !R::IsLive(object)) return false;
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(object), functionName);
    if (!fn) return false;
    ParamFrame frame(fn);
    return frame.valid() && ue_wrap::Call(object, frame);
}

bool CallWithPlayer(void* rod, const wchar_t* functionName, void* player) {
    if (!rod || !R::IsLive(rod)) return false;
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(rod), functionName);
    if (!fn) return false;
    ParamFrame frame(fn);
    return frame.valid() && frame.Set<void*>(P::name::HandUsePlayerParam, player) &&
           ue_wrap::Call(rod, frame);
}

bool SetComponentWorldPose(void* component, const FVector& location, const FRotator& rotation) {
    if (!component || !g_setWorldPose || !R::IsLive(component)) return false;
    ParamFrame frame(g_setWorldPose);
    if (!frame.valid() || !frame.Set<FVector>(L"NewLocation", location) ||
        !frame.Set<FRotator>(L"NewRotation", rotation) || !frame.Set<bool>(L"bSweep", false) ||
        !frame.Set<bool>(L"bTeleport", true)) return false;
    return ue_wrap::Call(component, frame);
}

void Park(void* component) {
    if (!component || !R::IsLive(component) || !E::IsPrimitiveComponent(component)) return;
    E::SetComponentSimulatePhysics(component, false);
    E::SetComponentCollisionEnabled(component, 0);
}

bool ResolveLayout() {
    if (!g_rodClass) g_rodClass = ue_wrap::object_index::ClassByName(P::name::FishingRodClass);
    if (!g_stringClass) g_stringClass = ue_wrap::object_index::ClassByName(P::name::FishingStringClass);
    if (!g_rodClass || !g_stringClass) return false;
    if (g_rodString < 0) g_rodString = R::FindPropertyOffset(g_rodClass, P::name::FishingRodStringProperty);
    if (g_rodLength < 0) g_rodLength = R::FindPropertyOffset(g_rodClass, P::name::FishingRodLengthProperty);
    if (g_rodPlayer < 0) g_rodPlayer = R::FindPropertyOffset(g_rodClass, P::name::FishingRodPlayerProperty);
    if (g_rodBait < 0) g_rodBait = R::FindPropertyOffset(g_rodClass, P::name::FishingRodBaitProperty);
    if (g_rodEnd < 0) g_rodEnd = R::FindPropertyOffset(g_rodClass, P::name::FishingRodEndProperty);
    if (g_buoy < 0) g_buoy = R::FindPropertyOffset(g_stringClass, P::name::FishingStringBuoyProperty);
    if (g_hook < 0) g_hook = R::FindPropertyOffset(g_stringClass, P::name::FishingStringHookProperty);
    if (g_baitMesh < 0) g_baitMesh = R::FindPropertyOffset(g_stringClass, P::name::FishingStringBaitMeshProperty);
    if (g_cable < 0) g_cable = R::FindPropertyOffset(g_stringClass, P::name::FishingStringCableProperty);
    if (g_catched < 0) g_catched = R::FindPropertyOffset(g_stringClass, P::name::FishingStringCatchedProperty);
    if (g_stringBait < 0) g_stringBait = R::FindPropertyOffset(g_stringClass, P::name::FishingStringBaitProperty);
    if (g_stringRod < 0) g_stringRod = R::FindPropertyOffset(g_stringClass, P::name::FishingStringRodProperty);
    if (!g_setWorldPose) {
        if (void* scene = R::FindClass(L"SceneComponent"))
            g_setWorldPose = R::FindFunction(scene, L"K2_SetWorldLocationAndRotation");
    }
    if (!g_attach) {
        if (void* scene = R::FindClass(L"SceneComponent")) g_attach = R::FindFunction(scene, L"K2_AttachToComponent");
    }
    return g_rodString >= 0 && g_rodLength >= 0 && g_rodPlayer >= 0 && g_rodBait >= 0 &&
           g_rodEnd >= 0 && g_buoy >= 0 && g_hook >= 0 && g_baitMesh >= 0 && g_cable >= 0 &&
           g_catched >= 0 && g_stringBait >= 0 && g_stringRod >= 0 && g_setWorldPose && g_attach;
}
}  // namespace

bool EnsureResolved() {
    if (g_resolved) return true;
    const uint64_t now = NowMs();
    if (now < g_nextTryMs) return false;
    g_nextTryMs = now + 1000;
    if (!g_namesResolved) {
        g_rodName = ue_wrap::fname_utils::StringToFName(P::name::FishingRodClass);
        g_stringName = ue_wrap::fname_utils::StringToFName(P::name::FishingStringClass);
        g_namesResolved = g_rodName.ComparisonIndex != 0 && g_stringName.ComparisonIndex != 0;
    }
    if (!g_namesResolved || !ResolveLayout()) {
        if (++g_attempts == 30) UE_LOGW("fishing_rod: reflection layout did not resolve; fishing sync remains off");
        return false;
    }
    g_resolved = true;
    UE_LOGI("fishing_rod: reflection layout resolved");
    return true;
}

bool IsFishingRod(void* actor) { return g_namesResolved && IsAName(actor, g_rodName); }
bool IsFishingString(void* actor) { return g_namesResolved && IsAName(actor, g_stringName); }

bool ReadRodState(void* rod, RodState& out) {
    out = RodState{};
    if (!g_resolved || !IsFishingRod(rod) || !R::IsLive(rod)) return false;
    void* stringActor = ReadObject(rod, g_rodString);
    out.stringActor = stringActor && R::IsLive(stringActor) ? stringActor : nullptr;
    std::memcpy(&out.length, reinterpret_cast<const uint8_t*>(rod) + g_rodLength, sizeof(out.length));
    out.bait = ReadName(rod, g_rodBait);
    return true;
}

void* ReadRodHolder(void* rod) { return g_resolved && R::IsLive(rod) ? ReadObject(rod, g_rodPlayer) : nullptr; }

bool WriteRodHolder(void* rod, void* holder) {
    if (!g_resolved || !R::IsLive(rod)) return false;
    std::memcpy(reinterpret_cast<uint8_t*>(rod) + g_rodPlayer, &holder, sizeof(holder));
    return true;
}

bool CallHandUseLmb(void* rod, void* player) { return CallWithPlayer(rod, P::name::FishingRodLmbFn, player); }
bool CallHandUseRmb(void* rod, void* player) { return CallWithPlayer(rod, P::name::FishingRodRmbFn, player); }
bool CallScrollUp(void* rod) { return CallVoid(rod, P::name::FishingRodUpFn); }
bool CallScrollDown(void* rod) { return CallVoid(rod, P::name::FishingRodDownFn); }

bool ReadStringState(void* actor, StringState& out) {
    out = StringState{};
    if (!g_resolved || !R::IsLive(actor) || !IsFishingString(actor)) return false;
    void* buoy = ReadObject(actor, g_buoy);
    void* hook = ReadObject(actor, g_hook);
    if (buoy && R::IsLive(buoy))
        out.hasBuoy = E::TryGetComponentLocation(buoy, out.buoyLoc) &&
                      E::TryGetComponentWorldRotation(buoy, out.buoyRot);
    if (hook && R::IsLive(hook))
        out.hasHook = E::TryGetComponentLocation(hook, out.hookLoc) &&
                      E::TryGetComponentWorldRotation(hook, out.hookRot);
    void* caught = ReadObject(actor, g_catched);
    out.catchedActor = caught && R::IsLive(caught) ? caught : nullptr;
    out.bait = ReadName(actor, g_stringBait);
    return out.hasBuoy && out.hasHook;
}

bool ReadWheelDelta(void* function, const uint8_t* locals, float& out) {
    if (!function || !locals) return false;
    if (function != g_wheelFunction) {
        g_wheelFunction = function;
        g_wheelOffset = -1;
        for (const R::ParamInfo& param : R::FunctionParams(function)) {
            if (param.size == static_cast<int32_t>(sizeof(float)) &&
                !(param.flags & (P::cpf::OutParm | P::cpf::ReturnParm))) {
                g_wheelOffset = param.offset;
                break;
            }
        }
    }
    if (g_wheelOffset < 0) return false;
    std::memcpy(&out, locals + g_wheelOffset, sizeof(out));
    return true;
}

int32_t GetMainPlayerOutParamOffset(void* function) {
    if (!function) return -1;
    if (function != g_mainPlayerFunction) {
        g_mainPlayerFunction = function;
        g_mainPlayerOffset = R::FindParamOffset(function, P::name::GetMainPlayerOutParam);
    }
    return g_mainPlayerOffset;
}

void* SpawnStringMirror(void* rod, const std::wstring& bait, const FVector& location, const FRotator& rotation) {
    if (!EnsureResolved()) return nullptr;
    void* actor = E::BeginDeferredSpawn(g_stringClass, location, rotation);
    if (!actor) return nullptr;
    if (rod && R::IsLive(rod)) std::memcpy(reinterpret_cast<uint8_t*>(actor) + g_stringRod, &rod, sizeof(rod));
    WriteName(actor, g_stringBait, bait);
    if (!E::FinishDeferredSpawn(actor, location, rotation)) {
        E::DestroyActor(actor);
        return nullptr;
    }
    E::SetActorTickEnabled(actor, false);
    E::SetActorEnableCollision(actor, false);
    Park(ReadObject(actor, g_buoy));
    Park(ReadObject(actor, g_hook));
    return actor;
}

bool DriveStringMirror(void* mirror, void* rod, float length, const FVector& buoyLoc,
                       const FRotator& buoyRot, const FVector& hookLoc, const FRotator& hookRot,
                       const std::wstring& bait, bool hasBait, bool attachCable) {
    if (!g_resolved || !R::IsLive(mirror)) return false;
    void* buoy = ReadObject(mirror, g_buoy);
    void* hook = ReadObject(mirror, g_hook);
    Park(buoy);
    Park(hook);
    SetComponentWorldPose(buoy, buoyLoc, buoyRot);
    SetComponentWorldPose(hook, hookLoc, hookRot);
    if (void* fn = R::FindDispatchFunctionCached(R::ClassOf(mirror), P::name::FishingStringLengthFn)) {
        ParamFrame frame(fn);
        if (frame.valid() && frame.Set<float>(L"Len", length)) ue_wrap::Call(mirror, frame);
    }
    if (ReadName(mirror, g_stringBait) != bait) WriteName(mirror, g_stringBait, bait);
    void* mesh = ReadObject(mirror, g_baitMesh);
    if (mesh && R::IsLive(mesh)) E::SetComponentVisible(mesh, hasBait, false);
    void* cable = ReadObject(mirror, g_cable);
    void* end = rod && R::IsLive(rod) ? ReadObject(rod, g_rodEnd) : nullptr;
    bool cableReady = !attachCable;
    if (cable && end && R::IsLive(cable) && R::IsLive(end)) {
        if (attachCable) {
            ParamFrame frame(g_attach);
            R::FName noName{};
            if (frame.valid() && frame.Set<void*>(L"Parent", end) &&
                frame.SetRaw(L"SocketName", &noName, sizeof(noName)) &&
                frame.Set<uint8_t>(L"LocationRule", 2) && frame.Set<uint8_t>(L"RotationRule", 2) &&
                frame.Set<uint8_t>(L"ScaleRule", 1) && frame.Set<bool>(L"bWeldSimulatedBodies", false))
                cableReady = ue_wrap::Call(cable, frame);
        }
    }
    return cableReady;
}

void ResetCache() {
    g_rodClass = g_stringClass = nullptr;
    g_rodString = g_rodLength = g_rodPlayer = g_rodBait = g_rodEnd = -1;
    g_buoy = g_hook = g_baitMesh = g_cable = g_catched = g_stringBait = g_stringRod = -1;
    g_setWorldPose = g_attach = nullptr;
    g_wheelFunction = g_mainPlayerFunction = nullptr;
    g_wheelOffset = g_mainPlayerOffset = -1;
    g_resolved = false;
    g_attempts = 0;
    g_nextTryMs = 0;
}
}  // namespace ue_wrap::fishing_rod

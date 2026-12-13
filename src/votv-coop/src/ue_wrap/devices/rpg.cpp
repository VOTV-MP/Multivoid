// The RPG and its rapid subclass share the base Blueprint's aim particle and RMB state.
#include "ue_wrap/devices/rpg.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile_names.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_skel_physics.h"

#include <cstring>

namespace ue_wrap::rpg {
namespace {

namespace E = ue_wrap::engine;
namespace R = ue_wrap::reflection;

// These native functions take a vector, rotator or a move with an FHitResult out parameter.
// Resolve the offsets once. Each ProcessEvent gets its own zeroed, aligned stack frame.
struct PoseCall {
    const wchar_t* name;
    bool move;
    bool actorRotation;
    CachedObjRef function;
    int32_t location = -1, rotation = -1, teleport = -1, result = -1;
    static constexpr int32_t kBytes = 256;

    void* Resolve(void* object) {
        if (!object) return nullptr;
        if (void* fn = function.Get()) return fn;
        void* fn = R::FindDispatchFunctionCached(R::ClassOf(object), name);
        const int32_t bytes = R::FunctionFrameSize(fn);
        if (!fn || bytes <= 0 || bytes > kBytes) return nullptr;
        const auto field = [fn, bytes](const wchar_t* key, int32_t size) {
            const int32_t off = R::FindParamOffset(fn, key);
            return off >= 0 && off <= bytes - size && R::FindParamSize(fn, key) == size ? off : -1;
        };
        if (move) {
            location = field(L"NewLocation", sizeof(FVector));
            teleport = field(L"bTeleport", sizeof(bool));
            if (location < 0 || teleport < 0 || field(L"bSweep", sizeof(bool)) < 0) return nullptr;
            if (actorRotation) {
                rotation = field(L"NewRotation", sizeof(FRotator));
                result = field(L"ReturnValue", sizeof(bool));
                if (rotation < 0 || result < 0) return nullptr;
            }
        } else {
            result = field(L"ReturnValue", actorRotation ? sizeof(FRotator) : sizeof(FVector));
            if (result < 0) return nullptr;
        }
        function.Set(fn);
        return fn;
    }
};

template <typename T>
bool ReadPoseValue(PoseCall& call, void* object, T& value) {
    void* fn = call.Resolve(object);
    alignas(16) uint8_t frame[PoseCall::kBytes]{};
    if (!fn || !R::CallFunction(object, fn, frame)) return false;
    std::memcpy(&value, frame + call.result, sizeof(value));
    return true;
}

enum class PositionWrite { CallFailed, Rejected, Applied };

PositionWrite WritePosition(PoseCall& call, void* object, const FVector& position, const FRotator* rotation) {
    void* fn = call.Resolve(object);
    if (!fn) return PositionWrite::CallFailed;
    alignas(16) uint8_t frame[PoseCall::kBytes]{};
    std::memcpy(frame + call.location, &position, sizeof(position));
    frame[call.teleport] = 1;
    if (rotation) std::memcpy(frame + call.rotation, rotation, sizeof(*rotation));
    if (!R::CallFunction(object, fn, frame)) return PositionWrite::CallFailed;
    return call.result < 0 || frame[call.result] != 0 ? PositionWrite::Applied : PositionWrite::Rejected;
}

bool ReadBit(void* object, R::BoolOffset& field, bool& value) {
    int32_t byte = 0;
    uint8_t mask = 0;
    if (!field.Of(object, byte, mask)) return false;
    value = (static_cast<const uint8_t*>(object)[byte] & mask) != 0;
    return true;
}

bool g_skipActivate = false;

bool ReadActive(void* component, bool& active) {
    static R::BoolOffset field{L"bIsActive"};
    return ReadBit(component, field, active);
}

}  // namespace

void* AimParticle(void* launcher) {
    static R::InstanceOffset particle{L"eff_aimLight"};
    const int32_t offset = particle.Of(launcher);
    if (offset < 0) return nullptr;
    void* component = nullptr;
    std::memcpy(&component, static_cast<const uint8_t*>(launcher) + offset, sizeof(component));
    return component && R::IsLive(component) ? component : nullptr;
}

bool IsLauncher(void* actor) {
    if (!actor) return false;
    void* cls = R::ClassOf(actor);
    for (int hops = 0; cls && hops < 16; ++hops, cls = R::SuperStructOf(cls))
        if (R::NameEquals(R::NameOf(cls), L"prop_funGun_rpg_C")) return true;
    return false;
}

RocketPoseRead ReadRocketPose(void* rocket, FVector& position, FRotator& rotation) {
    static PoseCall locationCall{profile::name::GetActorLocationFn, false, false};
    static PoseCall rotationCall{profile::name::GetActorRotationFn, false, true};
    if (!ReadPoseValue(locationCall, rocket, position)) return RocketPoseRead::Unavailable;
    return ReadPoseValue(rotationCall, rocket, rotation) ? RocketPoseRead::Complete : RocketPoseRead::PositionOnly;
}

bool MoveRocketCopy(void* rocket, const FVector& position, const FRotator& rotation) {
    static PoseCall move{L"K2_SetActorLocationAndRotation", true, true};
    const PositionWrite result = WritePosition(move, rocket, position, &rotation);
    if (result != PositionWrite::Rejected) return result == PositionWrite::Applied;

    // A redundant move can return false. Compare orientations to account for Euler readback near vertical flight.
    constexpr float kRotationToleranceDeg = 0.01f;
    FVector actualPosition{};
    FRotator actualRotation{};
    return ReadRocketPose(rocket, actualPosition, actualRotation) == RocketPoseRead::Complete &&
           actualPosition.X == position.X && actualPosition.Y == position.Y && actualPosition.Z == position.Z &&
           E::RotatorAngleDeg(actualRotation, rotation) <= kRotationToleranceDeg;
}

bool ReadAimPoint(void* launcher, bool& visible, FVector& point) {
    static R::BoolOffset aim{L"isAim"};
    bool aiming = false;
    if (!ReadBit(launcher, aim, aiming)) return false;
    visible = false;
    if (!aiming) return true;
    void* component = AimParticle(launcher);
    bool active = false, shown = false, hidden = false;
    if (!component || !ReadActive(component, active) || !E::ReadComponentVisible(component, shown) ||
        !E::ReadComponentHiddenInGame(component, hidden)) return false;
    visible = active && shown && !hidden;
    static PoseCall locationCall{profile::name::GetComponentLocationFn, false, false};
    return !visible || ReadPoseValue(locationCall, component, point);
}

bool PrepareAimPointMirror(void* launcher) {
    void* component = AimParticle(launcher);
    if (!component) return false;
    // The laser is a world point. Keep it fixed when the interpolated hand mirror moves between samples.
    return SetAimPoint(launcher, false) &&
           (!E::GetComponentAttachParent(component) || E::DetachComponentKeepWorld(component));
}

bool SetAimPoint(void* launcher, bool visible, const FVector* point) {
    void* component = AimParticle(launcher);
    bool active = false, shown = false, hidden = false;
    if (!component || !ReadActive(component, active) || !E::ReadComponentVisible(component, shown) ||
        !E::ReadComponentHiddenInGame(component, hidden)) return false;
    static PoseCall move{L"K2_SetWorldLocation", true, false};
    if (visible && point && WritePosition(move, component, *point, nullptr) != PositionWrite::Applied) return false;
    const bool visibilityChanged = shown != visible || hidden == visible;
    // A deactivating particle can still be active while its existing particles finish.
    if (visible && (visibilityChanged || !active) && !g_skipActivate && !component_calls::Activate(component, false))
        return false;
    if (!visible && active && !component_calls::SetActive(component, false, false)) return false;
    // SetComponentVisible writes both bVisible and bHiddenInGame, even when only the latter drifted.
    return !visibilityChanged || E::SetComponentVisible(component, visible, false);
}

void SkipActivateForDrill(bool on) { g_skipActivate = on; }

}  // namespace ue_wrap::rpg

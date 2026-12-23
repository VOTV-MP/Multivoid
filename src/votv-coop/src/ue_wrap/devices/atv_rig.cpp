// ue_wrap/devices/atv_rig.cpp -- see ue_wrap/devices/atv_rig.h.

#include "ue_wrap/devices/atv_rig.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/root_frame.h"
#include "ue_wrap/engine/engine.h"          // a part's place and turn
#include "ue_wrap/engine/engine_attach.h"   // the root's velocity
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_physics.h"  // a wheel body's velocity
#include "ue_wrap/engine/engine_skel_physics.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ue_wrap::atv_rig {
namespace {

namespace R = ue_wrap::reflection;

// A function of the rig's own class: a cut comes at up to 20 Hz, and the answer is held by the class's slot and serial, so a class a
// world change replaced is asked again. A miss is said once for each name.
void* RigFunction(void* atv, const wchar_t* name, bool& said) {
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(atv), name);
    if (!fn && !said) {
        said = true;
        UE_LOGE("atv: %ls unresolved -- a copy that drifts too far will not be put back", name);
    }
    return fn;
}

// A wheel this far from its axle is off its suspension (at rest it hangs about 21 cm from it): caught under the ground or a prop.
constexpr float kOffAxleCm = 60.f;

struct Wheel {
    const wchar_t* body;     // ATV_C's physics body, and the component the game's own teleportVehicle puts it at
    const wchar_t* axle;
    const wchar_t* locIn;    // vehicleGetParts' out names
    const wchar_t* rotIn;
    const wchar_t* locOut;   // teleportVehicleAdvanced's names
    const wchar_t* rotOut;
};
constexpr Wheel kWheels[] = {
    {L"frontWheel_R", L"ax_FR1", L"frontRight_location", L"frontRight_rotation", L"frontRight_location", L"frontRight_rotation"},
    {L"frontWheel_L", L"ax_FL1", L"frontLeft_location", L"frontLeftrotation", L"frontLeft_location", L"frontLeft_rotation"},
    {L"backWheelRoot", L"back", L"back_location", L"back_rotation", L"back_location", L"back_rotation"},
};
constexpr int kWheelCount = 3;
constexpr int kRear = 2;

// Wheel `i`'s body or axle component on `atv`, or null. The offsets are ATV_C's own, the same on its subclasses and after a reload.
void* Part(void* atv, int i, bool axle) {
    static int32_t sOff[kWheelCount][2] = {{-1, -1}, {-1, -1}, {-1, -1}};
    int32_t& off = sOff[i][axle ? 1 : 0];
    if (off < 0) off = R::FindPropertyOffset(R::ClassOf(atv), axle ? kWheels[i].axle : kWheels[i].body);
    return off < 0 ? nullptr : *reinterpret_cast<void* const*>(reinterpret_cast<const char*>(atv) + off);
}

// The component whose pose the brake holds the rear axle at: ATV_C puts backWheelRoot on it before it ties the axle's constraints.
void* BrakePose(void* atv) {
    static int32_t sOff = -1;
    if (sOff < 0) sOff = R::FindPropertyOffset(R::ClassOf(atv), L"backWheels");
    return sOff < 0 ? nullptr : *reinterpret_cast<void* const*>(reinterpret_cast<const char*>(atv) + sOff);
}

float Apart(const FVector& a, const FVector& b) {
    return std::sqrt((a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y) + (a.Z - b.Z) * (a.Z - b.Z));
}

template <class T>
bool Read(const ParamFrame& f, const wchar_t* name, T& out) {
    return f.GetRaw(name, &out, static_cast<int32_t>(sizeof(T)));
}

}  // namespace

bool TeleportRig(void* atv, const FVector& loc, const FRotator& rot, bool axleToBrake) {
    if (!atv) return false;
    static bool sSaidGet = false, sSaidPut = false;
    void* const getFn = RigFunction(atv, L"vehicleGetParts", sSaidGet);
    void* const putFn = RigFunction(atv, L"teleportVehicleAdvanced", sSaidPut);
    if (!getFn || !putFn) return false;
    ParamFrame get(getFn), put(putFn);
    if (!get.valid() || !put.valid() || !Call(atv, get)) return false;
    FVector rootAt{};
    FRotator rootRot{};
    // A part that does not read puts nothing: a zero written here would fling the rig to the world's origin.
    if (!Read(get, L"body_location", rootAt) || !Read(get, L"body_rotation", rootRot) || !put.Set<FVector>(L"body_location", loc) ||
        !put.Set<FRotator>(L"body_rotation", rot))
        return false;
    for (int i = 0; i < kWheelCount; ++i) {
        const Wheel& w = kWheels[i];
        FVector at{}, axleAt{};
        FRotator turn{};
        if (!Read(get, w.locIn, at) || !Read(get, w.rotIn, turn)) return false;
        if (axleToBrake && i == kRear) {
            void* const pose = BrakePose(atv);
            FRotator held{};
            if (pose && engine::TryGetComponentWorldRotation(pose, held)) turn = held;
        }
        void* const axle = Part(atv, i, true);
        if (axle && engine::TryGetComponentLocation(axle, axleAt) && Apart(at, axleAt) > kOffAxleCm) at = axleAt;
        if (!put.Set<FVector>(w.locOut, root_frame::FromRootFrame(root_frame::InRootFrame(at, rootAt, rootRot), loc, rot)) ||
            !put.Set<FRotator>(w.rotOut, root_frame::Turned(turn, rootRot, rot)))
            return false;
    }
    return Call(atv, put);
}

bool TeleportRigAtAxles(void* atv, const FVector& loc, const FRotator& rot) {
    static bool sSaid = false;
    void* const fn = atv ? RigFunction(atv, L"teleportVehicle", sSaid) : nullptr;
    if (!fn) return false;
    ParamFrame f(fn);
    return f.valid() && f.Set<FVector>(L"NewLocation", loc) && f.Set<FRotator>(L"NewRotation", rot) && Call(atv, f);
}

bool SetRigVelocity(void* atv, const FVector& lin, const FVector& ang) {
    if (!atv) return false;
    bool all = engine::SetActorRootPhysicsVelocity(atv, lin, ang);
    for (int i = 0; i < kWheelCount; ++i) {
        void* const wheel = Part(atv, i, false);
        all = wheel && engine::SetComponentLinearVelocity(wheel, lin.X, lin.Y, lin.Z) &&
              engine::SetComponentAngularVelocity(wheel, ang.X, ang.Y, ang.Z) && all;
    }
    return all;
}

float AxleOffBrake(void* atv) {
    void* const axle = atv ? Part(atv, kRear, false) : nullptr;
    void* const pose = atv ? BrakePose(atv) : nullptr;
    FRotator now{}, held{};
    if (!axle || !pose || !engine::TryGetComponentWorldRotation(axle, now) || !engine::TryGetComponentWorldRotation(pose, held)) return 0.f;
    // The axle turns about its own Y: its forward read in the held pose.
    const FVector ahead = root_frame::InRootFrame(root_frame::FromRootFrame({1.f, 0.f, 0.f}, FVector{}, now), FVector{}, held);
    return std::atan2(ahead.Z, ahead.X) * 180.f / 3.14159265f;
}

bool TurnAxle(void* atv, float deg) {
    void* const axle = atv ? Part(atv, kRear, false) : nullptr;
    FRotator now{};
    if (!axle || !engine::TryGetComponentWorldRotation(axle, now)) return false;
    return engine::SetComponentWorldRotation(axle, root_frame::Turned(FRotator{deg, 0.f, 0.f}, FRotator{}, now));
}

float FastestBody(void* atv) {
    FVector lin{}, ang{};
    if (!atv || !engine::GetActorRootPhysicsVelocity(atv, lin, ang)) return -1.f;
    float fastest = Apart(lin, FVector{});
    for (int i = 0; i < kWheelCount; ++i) {
        void* const wheel = Part(atv, i, false);
        if (!wheel || !engine::ReadBodyLinearVelocity(wheel, R::FName{}, lin)) return -1.f;
        fastest = (std::max)(fastest, Apart(lin, FVector{}));
    }
    return fastest;
}

float WheelOffAxle(void* atv, int wheel) {
    FVector at{}, axleAt{};
    if (!atv || wheel < 0 || wheel >= kWheelCount) return -1.f;
    void* const body = Part(atv, wheel, false);
    void* const axle = Part(atv, wheel, true);
    if (!body || !axle || !engine::TryGetComponentLocation(body, at) || !engine::TryGetComponentLocation(axle, axleAt)) return -1.f;
    return Apart(at, axleAt);
}

bool PullWheelOff(void* atv, int wheel, float cm) {
    FVector at{};
    void* const body = atv && wheel >= 0 && wheel < kWheelCount ? Part(atv, wheel, false) : nullptr;
    if (!body || !engine::TryGetComponentLocation(body, at)) return false;
    at.Z += cm;
    return engine::SetComponentWorldLocation(body, at);
}

}  // namespace ue_wrap::atv_rig

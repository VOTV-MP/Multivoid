#include "ue_wrap/devices/laptop.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_physics.h"
#include "ue_wrap/engine/engine_skel_physics.h"
#include "ue_wrap/world/world_singleton.h"

#include <array>
#include <cmath>
#include <cstring>

namespace ue_wrap::laptop {
namespace {

namespace R = reflection;
namespace E = engine;
namespace H = ufunction_hook;
using script_gate::Verdict;

constexpr size_t kParts = static_cast<size_t>(EquipmentPart::Count);
UE_FACT_FN(kSetTarget, "laptop_equipment", L"PhysicsHandleComponent",
           L"SetTargetLocationAndRotation", Declared);

struct Part {
    R::InstanceOffset child;
    R::InstanceOffset constraint;
    CachedObjRef boundJoint;
    CachedObjRef boundFirst;
    CachedObjRef boundSecond;
    FVector firstAttachment;
    FVector secondAttachment;
    float cableLength{};
    bool reportedFailure = false;
    bool reportedDriveFailure = false;
    bool reportedLimit = false;
};

std::array<Part, kParts> g_parts{{
    {R::InstanceOffset{L"pcpart_block"}, R::InstanceOffset{L"constr_block"}},
    {R::InstanceOffset{L"pcpart_keyboard"}, R::InstanceOffset{L"constr_keyboard"}},
    {R::InstanceOffset{L"pcpart_mouse"}, R::InstanceOffset{L"constr_mouse"}},
    {R::InstanceOffset{L"pcpart_zip"}, R::InstanceOffset{L"constr_zip"}},
    {R::InstanceOffset{L"pcpart_speakerR"}, R::InstanceOffset{L"constr_speaker"}},
}};

void* g_targetHook{};
int32_t g_targetLocationOffset = -1;
int32_t g_targetRotationOffset = -1;

void* ObjectMember(void* actor, R::InstanceOffset& member) {
    const int32_t offset = actor ? member.Of(actor) : -1;
    if (offset < 0) return nullptr;
    void* value = *reinterpret_cast<void* const*>(static_cast<const char*>(actor) + offset);
    return R::IsLive(value) ? value : nullptr;
}

void* ChildActor(void* laptop, Part& part) {
    static R::InstanceOffset childActor{L"ChildActor"};
    return ObjectMember(ObjectMember(laptop, part.child), childActor);
}

template <class T>
bool ReadField(void* type, const uint8_t* storage, const wchar_t* field, T& out) {
    const int32_t offset = type ? R::FindPropertyOffset(type, field) : -1;
    if (offset < 0) return false;
    std::memcpy(&out, storage + offset, sizeof(out));
    return true;
}

const uint8_t* StructField(void*& type, const uint8_t* storage, const wchar_t* field) {
    const int32_t offset = type ? R::FindPropertyOffset(type, field) : -1;
    type = offset >= 0 ? R::PropertyInnerStruct(type, field) : nullptr;
    return type ? storage + offset : nullptr;
}

bool ReadCable(void* joint, Part& part) {
    void* type = R::ClassOf(joint);
    const auto* instance = StructField(type, static_cast<const uint8_t*>(joint), L"ConstraintInstance");
    if (!instance || !ReadField(type, instance, L"Pos1", part.firstAttachment) ||
        !ReadField(type, instance, L"Pos2", part.secondAttachment)) return false;
    const auto* profile = StructField(type, instance, L"ProfileInstance");
    const auto* linear = StructField(type, profile, L"LinearLimit");
    return linear && ReadField(type, linear, L"Limit", part.cableLength) &&
           std::isfinite(part.cableLength) && part.cableLength > 0.f;
}

FVector Rotate(const FVector& p, float x, float y, float z, float w) {
    const FVector t{2.f * (y*p.Z - z*p.Y), 2.f * (z*p.X - x*p.Z), 2.f * (x*p.Y - y*p.X)};
    return {p.X + w*t.X + y*t.Z - z*t.Y, p.Y + w*t.Y + z*t.X - x*t.Z,
            p.Z + w*t.Z + x*t.Y - y*t.X};
}

FVector AttachmentPosition(const FTransform& transform, const FVector& point) {
    const FVector scaled{transform.SX*point.X, transform.SY*point.Y, transform.SZ*point.Z};
    const auto p = Rotate(scaled, transform.RotX, transform.RotY, transform.RotZ, transform.RotW);
    return {transform.TX + p.X, transform.TY + p.Y, transform.TZ + p.Z};
}

Verdict LimitGrabTarget(void* handle, void*, const uint8_t* parameters) {
    void* const body = E::ReadPhysicsHandleGrabbedComponent(handle);
    if (!body || !parameters) return Verdict::Run;
    for (Part& part : g_parts) {
        if (body != part.boundSecond.Get()) continue;

        FTransform anchor, held;
        FVector center;
        if (!E::ReadComponentWorldTransform(part.boundFirst.Get(), anchor) ||
            !E::ReadComponentWorldTransform(body, held) || !E::GetComponentCenterOfMass(body, center)) {
            if (!part.reportedDriveFailure)
                UE_LOGE("laptop: could not read the rigid bodies for a held equipment cable");
            part.reportedDriveFailure = true;
            return Verdict::Cancel;
        }
        FVector target;
        FRotator rotation;
        std::memcpy(&target, parameters + g_targetLocationOffset, sizeof(target));
        std::memcpy(&rotation, parameters + g_targetRotationOffset, sizeof(rotation));

        // pickupObject grabs at the centre of mass. Limit the cable socket at the requested
        // rotation, then translate that correction back to the handle's centre-of-mass target.
        const auto fixed = AttachmentPosition(anchor, part.firstAttachment);
        const auto end = AttachmentPosition(held, part.secondAttachment);
        const auto local = Rotate({end.X - center.X, end.Y - center.Y, end.Z - center.Z},
                                  -held.RotX, -held.RotY, -held.RotZ, held.RotW);
        float x, y, z, w;
        E::RotatorToQuat(rotation.Pitch, rotation.Yaw, rotation.Roll, x, y, z, w);
        const auto arm = Rotate(local, x, y, z, w);
        const FVector delta{target.X + arm.X - fixed.X, target.Y + arm.Y - fixed.Y, target.Z + arm.Z - fixed.Z};
        const float distanceSquared = delta.X*delta.X + delta.Y*delta.Y + delta.Z*delta.Z;
        if (distanceSquared <= part.cableLength*part.cableLength) return Verdict::Run;

        const float distance = std::sqrt(distanceSquared);
        const float correction = 1.f - part.cableLength / distance;
        target = {target.X - correction*delta.X, target.Y - correction*delta.Y, target.Z - correction*delta.Z};
        // The native pre-hook forwards reentrant calls directly to the original setter.
        if (!E::SetPhysicsHandleTarget(handle, target, rotation)) {
            if (!part.reportedDriveFailure)
                UE_LOGE("laptop: could not set the cable-limited equipment grab target");
            part.reportedDriveFailure = true;
        } else if (!part.reportedLimit) {
            UE_LOGI("laptop: limited equipment cable %zu grab target from %.1f to %.1f cm",
                    static_cast<size_t>(&part - g_parts.data()), distance, part.cableLength);
            part.reportedLimit = true;
        }
        return Verdict::Cancel;
    }
    return Verdict::Run;
}

bool ArmCableDrive() {
    const auto target = facts::Resolve(kSetTarget);
    if (!target) return false;
    if (g_targetHook != target.Fn()) {
        g_targetLocationOffset = R::FindParamOffset(target.Fn(), L"NewLocation");
        g_targetRotationOffset = R::FindParamOffset(target.Fn(), L"NewRotation");
        if (g_targetLocationOffset < 0 || g_targetRotationOffset < 0 || !H::InstallPreHook(target, &LimitGrabTarget))
            return false;
        g_targetHook = target.Fn();
    }
    return H::SetArmed(g_targetHook, &LimitGrabTarget, true);
}

}  // namespace

void* EquipmentActor(EquipmentPart part) {
    const auto index = static_cast<size_t>(part);
    if (index >= g_parts.size()) return nullptr;
    return ChildActor(world_singleton::Find(L"laptop_C"), g_parts[index]);
}

bool OwnsEquipmentActor(void* actor) {
    if (!actor || !E::IsChildActor(actor)) return false;
    void* const laptop = world_singleton::Find(L"laptop_C");
    if (!laptop || E::ParentActorOf(actor) != laptop) return false;
    for (Part& part : g_parts)
        if (ChildActor(laptop, part) == actor) return true;
    return false;
}

bool BindEquipmentCables() {
    void* const laptop = Instance();
    if (!laptop) return false;
    static R::InstanceOffset monitor{L"gamingPc"};
    void* const anchor = ObjectMember(laptop, monitor);
    void* const block = E::RootComponentOf(ChildActor(laptop, g_parts[0]));
    if (!anchor || !block) return false;

    // The Blueprint names ChildActorComponents as joint ends. Those have no rigid body.
    // The case ties to the stationary gamingPc mesh; the other wires start on the case.
    bool ready = true;
    for (size_t i = 0; i < g_parts.size(); ++i) {
        Part& part = g_parts[i];
        void* const joint = ObjectMember(laptop, part.constraint);
        void* const first = i == 0 ? anchor : block;
        void* const second = i == 0 ? block : E::RootComponentOf(ChildActor(laptop, part));
        if (joint && second && part.boundJoint.Get() == joint &&
            part.boundFirst.Get() == first && part.boundSecond.Get() == second) continue;
        if (!joint || !second || !ReadCable(joint, part) || !E::BindConstraintBodies(joint, first, second)) {
            if (!part.reportedFailure) {
                UE_LOGE("laptop: could not bind equipment cable %zu to its rigid bodies", i);
                part.reportedFailure = true;
            }
            ready = false;
            continue;
        }
        part.boundJoint.Set(joint);
        part.boundFirst.Set(first);
        part.boundSecond.Set(second);
        part.reportedFailure = false;
        part.reportedDriveFailure = false;
        part.reportedLimit = false;
        UE_LOGI("laptop: bound equipment cable %zu to %p/%p", i, first, second);
    }
    if (!ready) return false;
    if (ArmCableDrive()) return true;
    static bool reported = false;
    if (!reported) UE_LOGE("laptop: could not install the equipment cable grab limit");
    reported = true;
    return false;
}

void EndEquipmentCableDrive() {
    if (g_targetHook) H::SetArmed(g_targetHook, &LimitGrabTarget, false);
}

}  // namespace ue_wrap::laptop

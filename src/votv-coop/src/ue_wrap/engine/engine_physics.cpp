// ue_wrap/engine/engine_physics.cpp -- see ue_wrap/engine/engine_physics.h.

#include "ue_wrap/engine/engine_physics.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <cstdint>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

namespace ue_wrap::engine {
namespace {

namespace P = profile;
namespace R = reflection;

// Every frame here fits 64 bytes: SetSimulatePhysics takes 1, the two velocity setters 24,
// IsSimulatingPhysics 12, GetCenterOfMass 20. A UFunction whose frame outgrows it is refused at the resolve, so a
// recooked signature can never make ProcessEvent write past the buffer.
constexpr int32_t kFrameBytes = 64;

// One UFunction and the offsets of the two parameters its call writes or reads.
struct Thunk {
    const wchar_t* name;
    const wchar_t* param0;
    const wchar_t* param1;  // nullptr for a one-parameter call
    void*   fn = nullptr;
    ue_wrap::CachedObjRef cls;   // the class `fn` was found on, by slot and serial
    int32_t off0 = -1;
    int32_t off1 = -1;
    bool    missed = false;  // said once; the call is a no-op from then on
};

Thunk g_setSimulate{P::name::SetSimulatePhysicsFn, L"bSimulate", nullptr};
Thunk g_setLinVel{P::name::SetPhysicsLinearVelocityFn, L"NewVel", L"BoneName"};
Thunk g_setAngVel{P::name::SetPhysicsAngularVelocityInDegreesFn, L"NewAngVel", L"BoneName"};
Thunk g_isSimulating{P::name::IsSimulatingPhysicsFn, L"BoneName", L"ReturnValue"};
Thunk g_getCenterOfMass{P::name::GetCenterOfMassFn, L"BoneName", L"ReturnValue"};
Thunk g_putToSleep{P::name::PutRigidBodyToSleepFn, L"BoneName", nullptr};
Thunk g_closestPoint{P::name::GetClosestPointOnCollisionFn, L"Point", L"ReturnValue"};

// The class they are found on. A native class outlives every world, but the references are checked:
// a freed one is found again, and each thunk, holding the class it resolved on by slot and serial,
// resolves again, even when the new class sits at the old address. A native class is found at boot or
// never, so a miss is said once like a function's.
ue_wrap::CachedObjRef g_primitiveClass;

// Found up the class chain: IsSimulatingPhysics is declared on USceneComponent.
bool Resolve(Thunk& t) {
    if (t.missed) return false;
    if (!g_primitiveClass.Alive()) g_primitiveClass.Set(R::FindClass(P::name::PrimitiveComponentClass));
    void* cls = g_primitiveClass.Raw();
    if (t.fn && cls && t.cls.Alive() && t.cls.Raw() == cls) return true;
    t.cls.Set(cls);
    t.fn = cls ? R::FindDispatchFunction(cls, t.name, nullptr) : nullptr;
    const int32_t frame = t.fn ? R::FunctionFrameSize(t.fn) : 0;
    t.off0 = t.fn ? R::FindParamOffset(t.fn, t.param0) : -1;
    t.off1 = (t.fn && t.param1) ? R::FindParamOffset(t.fn, t.param1) : -1;
    if (!t.fn || frame > kFrameBytes || t.off0 < 0 || (t.param1 && t.off1 < 0)) {
        UE_LOGW("engine_physics: %ls did not resolve (class=%p fn=%p frame=%d %ls@%d) -- its call is a "
                "no-op", t.name, cls, t.fn, frame, t.param0, t.off0);
        t.fn = nullptr;
        t.missed = true;
        return false;
    }
    UE_LOGI("engine_physics: resolved %ls (frame=%d %ls@%d)", t.name, frame, t.param0, t.off0);
    return true;
}

// The component members of a class, found once per class name: its own and its generated parents', up to the
// first native class, whose members are not variables. A Blueprint's component variable is an instanced object
// member of pointer size. A deque, so an entry handed out stays where it is when another is added.
struct ClassMembers {
    R::FName name;
    std::vector<int32_t> offs;
};
std::deque<ClassMembers> g_componentMembers;  // a handful of classes

const std::vector<int32_t>& ComponentMembers(void* cls) {
    const R::FName& nm = R::NameOf(cls);
    for (const ClassMembers& m : g_componentMembers)
        if (m.name.ComparisonIndex == nm.ComparisonIndex && m.name.Number == nm.Number) return m.offs;
    ClassMembers& m = g_componentMembers.emplace_back(ClassMembers{nm, {}});
    for (void* c = cls; c; c = R::SuperStructOf(c)) {
        const std::wstring n = R::ToString(R::NameOf(c));
        if (n.size() < 2 || n.compare(n.size() - 2, 2, L"_C") != 0) break;
        for (const R::StructFieldInfo& f : R::EnumerateStructFields(c))
            if ((f.flags & P::cpf::InstancedReference) && f.size == static_cast<int32_t>(sizeof(void*)))
                m.offs.push_back(f.offset);
    }
    return m.offs;
}

bool SetVelocity(Thunk& t, void* component, float x, float y, float z) {
    if (!IsPrimitiveComponent(component) || !Resolve(t)) return false;
    unsigned char frame[kFrameBytes] = {};
    *reinterpret_cast<FVector*>(frame + t.off0) = FVector{x, y, z};
    *reinterpret_cast<R::FName*>(frame + t.off1) = R::FName{0, 0};  // None: the whole body
    return R::CallFunction(component, t.fn, frame);
}

}  // namespace

// Every call here checks it first. Dispatched on anything else, a UPrimitiveComponent function ran on the wrong
// layout and the ProcessEvent firewall absorbed the fault (a walk over an actor's ActorComponents did); anything
// else now gets the answer an unread body gets.
bool IsPrimitiveComponent(void* component) {
    if (!component || !R::IsLive(component)) return false;
    if (!g_primitiveClass.Alive()) g_primitiveClass.Set(R::FindClass(P::name::PrimitiveComponentClass));
    void* prim = g_primitiveClass.Raw();
    void* cls = R::ClassOf(component);
    return prim && cls && R::IsDescendantOfAny(cls, &prim, 1);
}

bool SetComponentSimulatePhysics(void* component, bool simulate) {
    if (!IsPrimitiveComponent(component) || !Resolve(g_setSimulate)) return false;
    unsigned char frame[kFrameBytes] = {};
    *reinterpret_cast<bool*>(frame + g_setSimulate.off0) = simulate;
    return R::CallFunction(component, g_setSimulate.fn, frame);
}

bool SetComponentLinearVelocity(void* component, float vx, float vy, float vz) {
    return SetVelocity(g_setLinVel, component, vx, vy, vz);
}

bool SetComponentAngularVelocity(void* component, float wx, float wy, float wz) {
    return SetVelocity(g_setAngVel, component, wx, wy, wz);
}

bool AddComponentAngularVelocity(void* component, float wx, float wy, float wz) {
    if (!IsPrimitiveComponent(component) || !Resolve(g_setAngVel)) return false;
    const int32_t addOff = R::FindParamOffset(g_setAngVel.fn, L"bAddToCurrent");
    if (addOff < 0) return false;
    unsigned char frame[kFrameBytes] = {};
    *reinterpret_cast<FVector*>(frame + g_setAngVel.off0) = FVector{wx, wy, wz};
    *reinterpret_cast<bool*>(frame + addOff) = true;
    *reinterpret_cast<R::FName*>(frame + g_setAngVel.off1) = R::FName{0, 0};  // None: the whole body
    return R::CallFunction(component, g_setAngVel.fn, frame);
}

bool PutComponentToSleep(void* component) {
    if (!IsPrimitiveComponent(component) || !Resolve(g_putToSleep)) return false;
    unsigned char frame[kFrameBytes] = {};
    *reinterpret_cast<R::FName*>(frame + g_putToSleep.off0) = R::FName{0, 0};  // None: the whole body
    return R::CallFunction(component, g_putToSleep.fn, frame);
}

float GetComponentDistanceToCollision(void* component, const FVector& point) {
    if (!IsPrimitiveComponent(component) || !Resolve(g_closestPoint)) return -1.f;
    unsigned char frame[kFrameBytes] = {};   // OutPointOnBody and BoneName (None) stay zero
    *reinterpret_cast<FVector*>(frame + g_closestPoint.off0) = point;
    if (!R::CallFunction(component, g_closestPoint.fn, frame)) return -1.f;
    return *reinterpret_cast<float*>(frame + g_closestPoint.off1);
}

bool IsComponentSimulatingPhysics(void* component) {
    if (!IsPrimitiveComponent(component) || !Resolve(g_isSimulating)) return false;
    unsigned char frame[kFrameBytes] = {};
    *reinterpret_cast<R::FName*>(frame + g_isSimulating.off0) = R::FName{0, 0};  // None: the whole body
    R::CallFunction(component, g_isSimulating.fn, frame);
    return *reinterpret_cast<bool*>(frame + g_isSimulating.off1);
}

bool GetComponentCenterOfMass(void* component, FVector& out) {
    if (!IsPrimitiveComponent(component) || !Resolve(g_getCenterOfMass)) return false;
    unsigned char frame[kFrameBytes] = {};
    *reinterpret_cast<R::FName*>(frame + g_getCenterOfMass.off0) = R::FName{0, 0};  // None: the whole body
    R::CallFunction(component, g_getCenterOfMass.fn, frame);
    out = *reinterpret_cast<FVector*>(frame + g_getCenterOfMass.off1);
    return true;
}

bool CallMainPlayerPickupFromUseTrace(void* puppet, ParamFrame& pickup) {
    if (!puppet || !R::IsLive(puppet) || !pickup.valid()) return false;
    int32_t offset = -1;
    uint8_t mask = 0;
    if (!R::FindBoolProperty(R::ClassOf(puppet), L"isLookingAt", offset, mask)) return false;
    // A puppet never ticks lookAtFunction. The checked host trace supplies that input to
    // pickupObject, which still runs the hit actor's own lookAt and grab checks.
    auto& field = static_cast<uint8_t*>(puppet)[offset];
    const uint8_t wasLooking = field & mask;
    field |= mask;
    CachedObjRef live;
    live.Set(puppet);
    const bool called = Call(puppet, pickup);
    if (live.Get()) field = (field & ~mask) | wasLooking;
    return called;
}

bool BindConstraintBodies(void* constraint, void* first, void* second) {
    if (!R::IsLive(constraint) || !IsPrimitiveComponent(first) || !IsPrimitiveComponent(second)) return false;
    void* cls = R::ClassOf(constraint);
    const int32_t instanceOffset = R::FindPropertyOffset(cls, L"ConstraintInstance");
    void* instanceType = R::PropertyInnerStruct(cls, L"ConstraintInstance");
    if (instanceOffset < 0 || !instanceType) return false;
    const auto* instance = static_cast<const uint8_t*>(constraint) + instanceOffset;
    const auto readVector = [&](const wchar_t* name, FVector& value) {
        const int32_t offset = R::FindPropertyOffset(instanceType, name);
        if (offset < 0) return false;
        std::memcpy(&value, instance + offset, sizeof(value));
        return true;
    };
    FVector pos[2], primary[2], secondary[2];
    if (!readVector(L"Pos1", pos[0]) || !readVector(L"Pos2", pos[1]) ||
        !readVector(L"PriAxis1", primary[0]) || !readVector(L"PriAxis2", primary[1]) ||
        !readVector(L"SecAxis1", secondary[0]) || !readVector(L"SecAxis2", secondary[1])) return false;

    ParamFrame bind(R::FindFunction(cls, L"SetConstrainedComponents"));
    void* setPosition = R::FindFunction(cls, L"SetConstraintReferencePosition");
    void* setOrientation = R::FindFunction(cls, L"SetConstraintReferenceOrientation");
    ParamFrame positions[] = {ParamFrame(setPosition), ParamFrame(setPosition)};
    ParamFrame orientations[] = {ParamFrame(setOrientation), ParamFrame(setOrientation)};
    if (!bind.valid() || !setPosition || !setOrientation ||
        !bind.Set(L"Component1", first) || !bind.Set(L"Component2", second)) return false;
    for (uint8_t frame = 0; frame < 2; ++frame) {
        if (!positions[frame].Set(L"Frame", frame) || !positions[frame].Set(L"RefPosition", pos[frame]) ||
            !orientations[frame].Set(L"Frame", frame) || !orientations[frame].Set(L"PriAxis", primary[frame]) ||
            !orientations[frame].Set(L"SecAxis", secondary[frame])) return false;
    }

    // SetConstrainedComponents updates both frames from the current transforms. Restore the original
    // frames before the next physics step so rebinding cannot change the cable's rest geometry.
    if (!Call(constraint, bind)) return false;
    for (uint8_t frame = 0; frame < 2; ++frame) {
        if (!Call(constraint, positions[frame]) || !Call(constraint, orientations[frame])) return false;
    }
    return true;
}

bool ConstraintActorsOf(void* constraint, void*& a1, void*& a2) {
    a1 = a2 = nullptr;
    // The fields of a native class, resolved once: the actor and the component name of each end.
    static int32_t sActor1 = -1, sActor2 = -1, sName1 = -1, sName2 = -1;
    static bool sResolved = false;
    if (!constraint || !R::IsLive(constraint)) return false;
    if (!sResolved) {
        void* cls = R::FindClass(L"PhysicsConstraintComponent");
        if (!cls) return false;   // the class is not found: the caller counts it unreadable (the seed latches once per world)
        sActor1 = R::FindPropertyOffset(cls, L"ConstraintActor1");
        sActor2 = R::FindPropertyOffset(cls, L"ConstraintActor2");
        sName1  = R::FindPropertyOffset(cls, L"ComponentName1");
        sName2  = R::FindPropertyOffset(cls, L"ComponentName2");
        sResolved = true;
        if (sActor1 < 0 || sActor2 < 0 || sName1 < 0 || sName2 < 0)
            UE_LOGW("engine_physics: a constraint's actors cannot be read (offsets %d/%d, names %d/%d)", sActor1, sActor2,
                    sName1, sName2);
    }
    if (sActor1 < 0 || sActor2 < 0 || sName1 < 0 || sName2 < 0) return false;
    const auto* base = static_cast<const uint8_t*>(constraint);
    std::memcpy(&a1, base + sActor1, sizeof(a1));
    std::memcpy(&a2, base + sActor2, sizeof(a2));
    // A blank actor field with a component name set means the constraint's own owner (UE4's documented convention for a
    // level-placed constraint; the engine source is not in this tree, so this is unconfirmed here).
    R::FName n1{}, n2{};
    std::memcpy(&n1, base + sName1, sizeof(n1));
    std::memcpy(&n2, base + sName2, sizeof(n2));
    if (!a1 && (n1.ComparisonIndex != 0 || n1.Number != 0)) a1 = R::OuterOf(constraint);
    if (!a2 && (n2.ComparisonIndex != 0 || n2.Number != 0)) a2 = R::OuterOf(constraint);
    return true;
}

int StopActorSimulating(void* actor) {
    void* cls = actor ? R::ClassOf(actor) : nullptr;
    if (!cls) return 0;
    if (!g_primitiveClass.Alive()) g_primitiveClass.Set(R::FindClass(P::name::PrimitiveComponentClass));
    void* prim = g_primitiveClass.Raw();
    if (!prim) return 0;
    int stopped = 0;
    for (int32_t off : ComponentMembers(cls)) {
        void* comp = *reinterpret_cast<void* const*>(static_cast<const char*>(actor) + off);
        // Only the actor's own: a variable can hold another actor's component.
        if (!comp || !R::IsLive(comp) || R::OuterOf(comp) != actor) continue;
        void* compCls = R::ClassOf(comp);
        if (!compCls || !R::IsDescendantOfAny(compCls, &prim, 1)) continue;
        if (!IsComponentSimulatingPhysics(comp)) continue;
        SetComponentSimulatePhysics(comp, false);
        ++stopped;
    }
    return stopped;
}

}  // namespace ue_wrap::engine

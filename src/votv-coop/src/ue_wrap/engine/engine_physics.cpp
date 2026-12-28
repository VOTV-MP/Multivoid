// ue_wrap/engine/engine_physics.cpp -- see ue_wrap/engine/engine_physics.h.

#include "ue_wrap/engine/engine_physics.h"

#include "ue_wrap/engine/body_contacts.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/types.h"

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
    const wchar_t* param0;  // nullptr for a call with no parameter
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
Thunk g_wakeAll{P::name::WakeAllRigidBodiesFn, nullptr, nullptr};
Thunk g_closestPoint{P::name::GetClosestPointOnCollisionFn, L"Point", L"ReturnValue"};
Thunk g_setGravity{P::name::SetEnableGravityFn, L"bGravityEnabled", nullptr};
Thunk g_isGravity{P::name::IsGravityEnabledFn, L"ReturnValue", nullptr};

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
    t.off0 = (t.fn && t.param0) ? R::FindParamOffset(t.fn, t.param0) : -1;
    t.off1 = (t.fn && t.param1) ? R::FindParamOffset(t.fn, t.param1) : -1;
    const wchar_t* const first = t.param0 ? t.param0 : L"no parameter";
    if (!t.fn || frame > kFrameBytes || (t.param0 && t.off0 < 0) || (t.param1 && t.off1 < 0)) {
        UE_LOGW("engine_physics: %ls did not resolve (class=%p fn=%p frame=%d %ls@%d) -- its call is a "
                "no-op", t.name, cls, t.fn, frame, first, t.off0);
        t.fn = nullptr;
        t.missed = true;
        return false;
    }
    UE_LOGI("engine_physics: resolved %ls (frame=%d %ls@%d)", t.name, frame, first, t.off0);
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
    // On a change from off to on only, and before it: what the caller gives the body next (a speed, sleep) stands.
    if (simulate && !IsComponentSimulatingPhysics(component)) RenewContactPairs(component);
    unsigned char frame[kFrameBytes] = {};
    *reinterpret_cast<bool*>(frame + g_setSimulate.off0) = simulate;
    return R::CallFunction(component, g_setSimulate.fn, frame);
}

bool SetComponentEnableGravity(void* component, bool enabled) {
    if (!IsPrimitiveComponent(component) || !Resolve(g_setGravity)) return false;
    unsigned char frame[kFrameBytes] = {};
    *reinterpret_cast<bool*>(frame + g_setGravity.off0) = enabled;
    return R::CallFunction(component, g_setGravity.fn, frame);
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

bool WakeComponentBodies(void* component) {
    if (!IsPrimitiveComponent(component) || !Resolve(g_wakeAll)) return false;
    unsigned char frame[kFrameBytes] = {};
    return R::CallFunction(component, g_wakeAll.fn, frame);
}

float GetComponentDistanceToCollision(void* component, const FVector& point) {
    if (!IsPrimitiveComponent(component) || !Resolve(g_closestPoint)) return -1.f;
    unsigned char frame[kFrameBytes] = {};   // OutPointOnBody and BoneName (None) stay zero
    *reinterpret_cast<FVector*>(frame + g_closestPoint.off0) = point;
    if (!R::CallFunction(component, g_closestPoint.fn, frame)) return -1.f;
    return *reinterpret_cast<float*>(frame + g_closestPoint.off1);
}

bool IsComponentGravityEnabled(void* component) {
    if (!IsPrimitiveComponent(component) || !Resolve(g_isGravity)) return false;
    unsigned char frame[kFrameBytes] = {};
    R::CallFunction(component, g_isGravity.fn, frame);
    return *reinterpret_cast<bool*>(frame + g_isGravity.off0);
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

namespace {

// The actor that owns the body one end of a constraint names: a blank actor with a component named is the constraint's own
// owner, and a named child-actor component stands for the actor it spawned. A name that is no member of the owner's class
// leaves the owner.
void* NamedEnd(void* constraint, void* actor, const R::FName& component) {
    if (component.ComparisonIndex == 0 && component.Number == 0) return actor;
    if (!actor) actor = R::OuterOf(constraint);
    if (!actor || !R::IsLive(actor)) return actor;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(actor), R::ToString(component).c_str());
    void* const comp = off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(actor) + off) : nullptr;
    if (!comp || !R::IsLive(comp) || R::ClassNameOf(comp) != L"ChildActorComponent") return actor;
    static int32_t sChild = -1;
    if (sChild < 0) sChild = R::FindPropertyOffset(R::ClassOf(comp), L"ChildActor");
    return sChild >= 0 ? *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(comp) + sChild) : nullptr;
}

}  // namespace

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
    R::FName n1{}, n2{};
    std::memcpy(&n1, base + sName1, sizeof(n1));
    std::memcpy(&n2, base + sName2, sizeof(n2));
    a1 = NamedEnd(constraint, a1, n1);
    a2 = NamedEnd(constraint, a2, n2);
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

bool GrabWithPhysicsHandle(void* handle, void* component, const FVector& location, const FRotator& rotation) {
    if (!handle || !R::IsLive(handle) || !IsPrimitiveComponent(component)) return false;
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(handle), L"GrabComponentAtLocationWithRotation");
    ParamFrame f(fn);
    return fn && f.valid() && f.Set<void*>(L"Component", component) && f.Set<R::FName>(L"InBoneName", R::FName{0, 0}) &&
           f.Set<FVector>(L"Location", location) && f.Set<FRotator>(L"Rotation", rotation) && Call(handle, f);
}

bool ReleasePhysicsHandle(void* handle) {
    if (!handle || !R::IsLive(handle)) return false;
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(handle), L"ReleaseComponent");
    ParamFrame f(fn);
    return fn && f.valid() && Call(handle, f);
}

}  // namespace ue_wrap::engine

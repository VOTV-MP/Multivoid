// ue_wrap/engine/engine_attach.cpp -- generic actor root-physics substrate (Principle 7 engine
// wrapper; no network or gameplay state).
//
// These operate on an actor's ROOT primitive component via K2_GetRootComponent, NEVER the
// Aprop_C-specific StaticMesh, so they work on the non-Aprop_C trash clump as well.
// `ue_wrap::prop::GetStaticMesh` returns null for that lineage on purpose -- the mesh offset is a
// stray byte there, and running physics on what it reads was a use-after-free. The held-clump
// mirror (coop::remote_prop) uses these to go kinematic while
// held (SetSimulatePhysics false) and to re-enable physics and apply the throw velocity on
// release: the mannequin model for the non-keyable clump.

#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_physics.h"  // IsPrimitiveComponent, the simulate and velocity setters

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"

#include <cstdint>
#include <cstring>

namespace ue_wrap::engine {
namespace {

namespace P = profile;
namespace R = reflection;

// Cached UFunctions (resolve once; re-resolve if the owning class is freed). Plain
// void* caches, game-thread only.
void* g_getRootFn = nullptr;  // Actor::K2_GetRootComponent
void* g_getLinFn  = nullptr;  // PrimitiveComponent::GetPhysicsLinearVelocity
void* g_getAngFn  = nullptr;  // PrimitiveComponent::GetPhysicsAngularVelocityInDegrees
void* g_setCollFn = nullptr;  // PrimitiveComponent::SetCollisionEnabled
void* g_getCollFn = nullptr;  // PrimitiveComponent::GetCollisionEnabled
void* g_getObjTypeFn = nullptr;  // PrimitiveComponent::GetCollisionObjectType
void* g_setObjTypeFn = nullptr;  // PrimitiveComponent::SetCollisionObjectType
void* g_setNotifyHitFn = nullptr;  // PrimitiveComponent::SetNotifyRigidBodyCollision
void* g_isAwakeFn = nullptr;  // PrimitiveComponent::IsAnyRigidBodyAwake
void* g_getMatFn  = nullptr;  // PrimitiveComponent::GetMaterial
void* g_getMassFn = nullptr;  // PrimitiveComponent::GetMass
void* g_getPhysMatFn = nullptr;  // MaterialInterface::GetPhysicalMaterial
void* g_attachCompFn = nullptr;  // Actor::K2_AttachToComponent
void* g_attachActorFn = nullptr; // Actor::K2_AttachToActor
void* g_detachFn     = nullptr;  // Actor::K2_DetachFromActor
void* g_getParentFn  = nullptr;  // Actor::GetAttachParentActor

constexpr int     kMaxWalk     = 64;    // components a walk visits: a Kerfus carries about twenty
constexpr int32_t kMaxChildren = 256;   // an AttachChildren count past this is not a count

void* ActorFn(void** cache, const wchar_t* name) {
    if (!*cache) {
        if (void* c = R::FindClass(L"Actor")) *cache = R::FindFunction(c, name);
    }
    return *cache;
}
void* PrimFn(void** cache, const wchar_t* name) {
    if (!*cache) {
        if (void* c = R::FindClass(L"PrimitiveComponent")) *cache = R::FindFunction(c, name);
    }
    return *cache;
}

}  // namespace

void* RootComponentOf(void* actor) {
    if (!actor || !R::IsLive(actor)) return nullptr;
    void* fn = ActorFn(&g_getRootFn, L"K2_GetRootComponent");
    if (!fn) return nullptr;
    ParamFrame f(fn);
    if (!Call(actor, f)) return nullptr;
    void* root = f.Get<void*>(L"ReturnValue");
    return (root && R::IsLive(root)) ? root : nullptr;
}

namespace {

// The root when it is a primitive component, the only layout the body calls dispatch on; null otherwise.
void* PrimitiveRootOf(void* actor) {
    void* root = RootComponentOf(actor);
    return IsPrimitiveComponent(root) ? root : nullptr;
}

void* ReadPtrAt(const void* obj, size_t off) {
    return *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(obj) + off);
}

}  // namespace

bool SetActorSimulatePhysics(void* actor, bool simulate) {
    void* root = PrimitiveRootOf(actor);
    return root && SetComponentSimulatePhysics(root, simulate);
}

bool IsActorRootSimulatingPhysics(void* actor) {
    void* root = PrimitiveRootOf(actor);
    return root && IsComponentSimulatingPhysics(root);
}

bool SetActorRootMovable(void* actor) {
    // Force the root component Movable so a subsequent SetActorLocation/Rotation actually takes. A
    // Static component silently no-ops the teleport and the K2 call still returns true, which is
    // how a save-loaded chipPile, resting at Static mobility, ignored its join-window snap to the
    // host position and logged "applied" while the drift stayed. Movable also re-registers the
    // render state; SetComponentMobility carries the same note.
    void* root = RootComponentOf(actor);
    if (!root) return false;
    return SetComponentMobility(root, /*EComponentMobility::Movable=*/2);
}

bool GetActorRootPhysicsVelocity(void* actor, FVector& outLin, FVector& outAng) {
    outLin = FVector{}; outAng = FVector{};
    void* root = PrimitiveRootOf(actor);
    if (!root) return false;
    void* getLin = PrimFn(&g_getLinFn, L"GetPhysicsLinearVelocity");
    void* getAng = PrimFn(&g_getAngFn, L"GetPhysicsAngularVelocityInDegrees");
    if (!getLin || !getAng) return false;
    // BoneName defaults to NAME_None (the root body) -- ParamFrame zero-inits it.
    { ParamFrame f(getLin); if (!Call(root, f)) return false; outLin = f.Get<FVector>(L"ReturnValue"); }
    { ParamFrame f(getAng); if (!Call(root, f)) return false; outAng = f.Get<FVector>(L"ReturnValue"); }
    return true;
}

bool GetActorRootLinearVelocity(CachedObjRef& root, void* actor, FVector& outLin) {
    outLin = FVector{};
    void* comp = root.Get();
    if (!comp) {   // resolved once per record; again only when the cached root died or was replaced
        comp = PrimitiveRootOf(actor);
        if (!comp) return false;
        root.Set(comp);
    }
    void* getLin = PrimFn(&g_getLinFn, L"GetPhysicsLinearVelocity");
    if (!getLin) return false;
    ParamFrame f(getLin);
    if (!Call(comp, f)) return false;
    outLin = f.Get<FVector>(L"ReturnValue");
    return true;
}

bool SetActorRootCollisionEnabled(void* actor, uint8_t collisionType) {
    // collisionType: 0=NoCollision 1=QueryOnly 2=PhysicsOnly 3=QueryAndPhysics.
    // The thrown clump mirror needs 3 so it collides with the world + lands (the
    // bare-spawned mirror otherwise sinks through the floor on release).
    return SetComponentCollisionEnabled(PrimitiveRootOf(actor), collisionType);
}

int GetActorRootCollisionEnabled(void* actor) {
    return GetComponentCollisionEnabled(PrimitiveRootOf(actor));
}

bool SetComponentCollisionEnabled(void* component, uint8_t collisionType) {
    if (!IsPrimitiveComponent(component)) return false;
    void* fn = PrimFn(&g_setCollFn, L"SetCollisionEnabled");
    if (!fn) { UE_LOGW("engine: SetCollisionEnabled unresolved"); return false; }
    ParamFrame f(fn);
    f.Set<uint8_t>(L"NewType", collisionType);
    return Call(component, f);
}

int GetComponentCollisionEnabled(void* component) {
    if (!IsPrimitiveComponent(component)) return -1;
    void* fn = PrimFn(&g_getCollFn, L"GetCollisionEnabled");
    if (!fn) { UE_LOGW("engine: GetCollisionEnabled unresolved"); return -1; }
    ParamFrame f(fn);
    if (!f.valid() || !Call(component, f)) return -1;
    return static_cast<int>(f.Get<uint8_t>(L"ReturnValue"));
}

int GetComponentCollisionObjectType(void* component) {
    if (!IsPrimitiveComponent(component)) return -1;
    void* fn = PrimFn(&g_getObjTypeFn, L"GetCollisionObjectType");
    if (!fn) { UE_LOGW("engine: GetCollisionObjectType unresolved"); return -1; }
    ParamFrame f(fn);
    if (!f.valid() || !Call(component, f)) return -1;
    return static_cast<int>(f.Get<uint8_t>(L"ReturnValue"));
}

bool SetComponentCollisionObjectType(void* component, uint8_t channel) {
    if (!IsPrimitiveComponent(component)) return false;
    void* fn = PrimFn(&g_setObjTypeFn, L"SetCollisionObjectType");
    if (!fn) { UE_LOGW("engine: SetCollisionObjectType unresolved"); return false; }
    ParamFrame f(fn);
    f.Set<uint8_t>(L"Channel", channel);
    return Call(component, f);
}

bool SetActorRootNotifyRigidBodyCollision(void* actor, bool notify) {
    // Toggle the root primitive's OnComponentHit notification. Disabling it stops the BP's
    // ComponentHit-bound events from firing without changing whether the body physically
    // collides. Used to silence a mirror trash-clump's own ground-hit handler (which would
    // otherwise BeginDeferredActorSpawnFromClass(pile) on landing -> a DUPLICATE pile on top
    // of the host's authoritative one). The clump's StaticMesh is its root (the same body the
    // root-based collision/velocity setters drive on release), so this targets it. Game thread.
    void* root = PrimitiveRootOf(actor);
    if (!root) return false;
    void* fn = PrimFn(&g_setNotifyHitFn, L"SetNotifyRigidBodyCollision");
    if (!fn) { UE_LOGW("engine: SetNotifyRigidBodyCollision unresolved"); return false; }
    ParamFrame f(fn);
    f.Set<bool>(L"bNewNotifyRigidBodyCollision", notify);
    return Call(root, f);
}

int ReadActorRootBodyAwake(void* actor) {
    void* root = PrimitiveRootOf(actor);
    if (!root) return -1;
    void* fn = PrimFn(&g_isAwakeFn, L"IsAnyRigidBodyAwake");
    if (!fn) return -1;
    ParamFrame f(fn);
    if (!Call(root, f)) return -1;
    return f.Get<bool>(L"ReturnValue") ? 1 : 0;
}

bool IsActorRootBodyAtRest(void* actor) {
    // True ONLY if we positively confirmed the root rigid body is at rest (no body
    // awake -- covers both an asleep simulating body and a non-simulating one).
    // Returns false on ANY resolution failure: the host uses this to decide whether
    // to stamp kAtRest, and we must NEVER claim a rest we couldn't verify (a false
    // kAtRest would tell the client to sleep a body the host actually has moving).
    return ReadActorRootBodyAwake(actor) == 0;
}

bool SetActorRootPhysicsVelocity(void* actor, const FVector& lin, const FVector& ang) {
    void* root = PrimitiveRootOf(actor);
    if (!root) return false;
    const bool linRan = SetComponentLinearVelocity(root, lin.X, lin.Y, lin.Z);
    const bool angRan = SetComponentAngularVelocity(root, ang.X, ang.Y, ang.Z);
    return linRan && angRan;
}

// Angular WITHOUT touching linear: assigning a linear velocity to a settled constraint rig
// wakes it and it sinks, so the ATV mirror must be able to follow an author that is TURNING
// while parked without being pushed. Two quantities, two gates -- a single call that writes
// both forces the caller to use one rule for both.
bool SetActorRootPhysicsAngularVelocity(void* actor, const FVector& ang) {
    void* root = PrimitiveRootOf(actor);
    return root && SetComponentAngularVelocity(root, ang.X, ang.Y, ang.Z);
}

float GetActorRootMass(void* actor) {
    void* root = PrimitiveRootOf(actor);
    if (!root) return 0.f;
    void* getMass = PrimFn(&g_getMassFn, L"GetMass");
    if (!getMass) return 0.f;
    ParamFrame f(getMass);
    if (!Call(root, f)) return 0.f;
    return f.Get<float>(L"ReturnValue");
}

void* GetActorRootPhysicalMaterial(void* actor) {
    // Root surface -> physical material, the same resolution a blocking trace's
    // hit.PhysMat does on the hit face. Feeds lib_C::physSound for actors that are
    // NOT prop_C descendants (the trash clump derives from plain Actor -- it has no
    // physicsImpact component to read a cached PhysMat from).
    void* root = PrimitiveRootOf(actor);
    if (!root) return nullptr;
    void* getMat = PrimFn(&g_getMatFn, L"GetMaterial");
    if (!getMat) return nullptr;
    void* mat = nullptr;
    { ParamFrame f(getMat);
      f.Set<int32_t>(L"ElementIndex", 0);
      if (!Call(root, f)) return nullptr;
      mat = f.Get<void*>(L"ReturnValue"); }
    if (!mat || !R::IsLive(mat)) return nullptr;
    // GetPhysicalMaterial is virtual on UMaterialInterface (instance walks to its
    // parent material's assignment) -- the native thunk handles the dispatch.
    if (!g_getPhysMatFn) {
        if (void* c = R::FindClass(L"MaterialInterface"))
            g_getPhysMatFn = R::FindFunction(c, L"GetPhysicalMaterial");
    }
    if (!g_getPhysMatFn) return nullptr;
    ParamFrame f(g_getPhysMatFn);
    if (!Call(mat, f)) return nullptr;
    void* physmat = f.Get<void*>(L"ReturnValue");
    return (physmat && R::IsLive(physmat)) ? physmat : nullptr;
}

namespace {

// AActor::K2_AttachToComponent with these EAttachmentRule values; a null `socket` is NAME_None.
bool AttachToComponent(void* actor, void* component, const wchar_t* socket, uint8_t location, uint8_t rotation,
                       uint8_t scale, bool weld) {
    if (!actor || !R::IsLive(actor) || !component || !R::IsLive(component)) return false;
    void* fn = ActorFn(&g_attachCompFn, L"K2_AttachToComponent");
    if (!fn) { UE_LOGW("engine: K2_AttachToComponent unresolved -- cannot attach to a component"); return false; }
    R::FName sock = socket ? ue_wrap::fname_utils::StringToFName(socket) : R::FName{};
    ParamFrame f(fn);
    f.Set<void*>(L"Parent", component);
    f.SetRaw(L"SocketName", &sock, sizeof(sock));
    f.Set<uint8_t>(L"LocationRule", location);
    f.Set<uint8_t>(L"RotationRule", rotation);
    f.Set<uint8_t>(L"ScaleRule", scale);
    f.Set<bool>(L"bWeldSimulatedBodies", weld);
    if (!Call(actor, f)) return false;
    // The attach answers nothing and the engine may refuse it: the parent read back is the answer.
    void* root = RootComponentOf(actor);
    return root && ReadPtrAt(root, P::off::USceneComponent_AttachParent) == component;
}

}  // namespace

bool AttachActorToComponentSocket(void* actor, void* component, const wchar_t* socket) {
    // Generic socket-attach (distinct from AttachActorToRagdollBody, which resolves a body
    // skeletal mesh + pelvis bone): attach `actor` directly to `component` at the named
    // SOCKET, SNAPPED to the socket transform so it follows the socket each frame. Used for
    // the Killer Wisp grab-hold (victim puppet -> wisp mesh 'playerGrab' socket). KeepWorld
    // scale so the attached actor does not inherit the wisp's scale. Game thread.
    return AttachToComponent(actor, component, socket, /*SnapToTarget=*/2, /*SnapToTarget=*/2, /*KeepWorld=*/1,
                             false);
}

bool AttachActorToComponentKeepWorld(void* actor, void* component, bool weld) {
    return AttachToComponent(actor, component, nullptr, /*KeepWorld=*/1, /*KeepWorld=*/1, /*KeepWorld=*/1, weld);
}

bool AttachActorToActorKeepWorld(void* actor, void* parent, bool weld) {
    if (!actor || !R::IsLive(actor) || !parent || !R::IsLive(parent)) return false;
    void* fn = ActorFn(&g_attachActorFn, L"K2_AttachToActor");
    if (!fn) { UE_LOGW("engine: K2_AttachToActor unresolved -- cannot attach to an actor"); return false; }
    ParamFrame f(fn);
    f.Set<void*>(L"ParentActor", parent);       // SocketName stays NAME_None: ParamFrame zero-inits it
    f.Set<uint8_t>(L"LocationRule", uint8_t{1});  // EAttachmentRule::KeepWorld
    f.Set<uint8_t>(L"RotationRule", uint8_t{1});
    f.Set<uint8_t>(L"ScaleRule",    uint8_t{1});
    f.Set<bool>(L"bWeldSimulatedBodies", weld);
    if (!Call(actor, f)) return false;
    void* now = nullptr;   // read back, as for the socket attach
    return GetAttachParentActor(actor, now) && now == parent;
}

bool DetachActorFromParent(void* actor) {
    // Generic detach (K2_DetachFromActor, KeepWorld) -- leaves `actor` where the attach
    // left it so a subsequent pose-drive / ragdoll takes over cleanly. Game thread.
    if (!actor || !R::IsLive(actor)) return false;
    void* fn = ActorFn(&g_detachFn, L"K2_DetachFromActor");
    if (!fn) { UE_LOGW("engine: K2_DetachFromActor unresolved -- cannot detach"); return false; }
    ParamFrame f(fn);
    f.Set<uint8_t>(L"LocationRule", uint8_t{1});       // EDetachmentRule::KeepWorld
    f.Set<uint8_t>(L"RotationRule", uint8_t{1});       // KeepWorld
    f.Set<uint8_t>(L"ScaleRule",    uint8_t{1});       // KeepWorld
    return Call(actor, f);
}

bool GetAttachParentActor(void* actor, void*& parent) {
    parent = nullptr;
    if (!actor || !R::IsLive(actor)) return false;
    void* fn = ActorFn(&g_getParentFn, L"GetAttachParentActor");
    if (!fn) return false;
    ParamFrame f(fn);
    if (!Call(actor, f)) return false;
    void* p = f.Get<void*>(L"ReturnValue");
    parent = (p && R::IsLive(p)) ? p : nullptr;
    return true;
}

int AttachedCharactersOf(void* actor, AttachedCharacter* out, int max) {
    if (!out || max <= 0) return 0;
    void* root = RootComponentOf(actor);
    if (!root) return 0;
    void* stack[kMaxWalk];
    int top = 0, visited = 0, n = 0;
    stack[top++] = root;
    while (top > 0 && visited < kMaxWalk) {
        const uint8_t* comp = static_cast<const uint8_t*>(stack[--top]);
        ++visited;
        void* const* children = *reinterpret_cast<void* const* const*>(comp + P::off::USceneComponent_AttachChildren);
        const int32_t num = *reinterpret_cast<const int32_t*>(comp + P::off::USceneComponent_AttachChildren + 8);
        if (!children || num <= 0 || num > kMaxChildren) continue;
        for (int32_t i = 0; i < num; ++i) {
            void* child = children[i];
            if (!child || !R::IsLive(child)) continue;
            void* owner = R::OuterOf(child);
            if (owner == actor) {
                if (top < kMaxWalk) stack[top++] = child;
                continue;
            }
            // Another actor's component: that actor is attached here. A Character, the one that has a movement,
            // is listed once.
            void* movement = owner ? GetCharacterMovementComponent(owner) : nullptr;
            if (!movement) continue;
            bool listed = false;
            for (int j = 0; j < n; ++j) listed = listed || out[j].character == owner;
            if (listed || n >= max) continue;
            void* updated = ReadPtrAt(movement, P::off::UMovementComponent_UpdatedComponent);
            out[n++] = AttachedCharacter{owner, movement, (updated && R::IsLive(updated)) ? updated : nullptr};
        }
    }
    return n;
}

int OwnPrimitiveComponents(void* actor, std::vector<void*>& out, OwnWalkStop& stop) {
    stop = OwnWalkStop{};
    out.clear();
    void* root = RootComponentOf(actor);
    if (!root) return 0;
    void* stack[kMaxWalk];
    int top = 0, visited = 0;
    int largest = 0;
    // Every -1 leaves through here, so the counts are the ones at the bound.
    const auto stopAt = [&](WalkBound bound, int limit) {
        stop = OwnWalkStop{bound, limit, static_cast<int>(out.size()), visited, largest};
        return -1;
    };
    stack[top++] = root;
    while (top > 0) {
        if (visited >= kMaxWalk) return stopAt(WalkBound::ComponentsVisited, kMaxWalk);   // the walk's bound: the list would be partial
        void* const self = stack[--top];
        ++visited;
        if (IsPrimitiveComponent(self)) out.push_back(self);
        const uint8_t* comp = static_cast<const uint8_t*>(self);
        void* const* children = *reinterpret_cast<void* const* const*>(comp + P::off::USceneComponent_AttachChildren);
        const int32_t num = *reinterpret_cast<const int32_t*>(comp + P::off::USceneComponent_AttachChildren + 8);
        if (!children || num <= 0) continue;
        if (num > largest) largest = static_cast<int>(num);
        if (num > kMaxChildren) return stopAt(WalkBound::ChildrenPerComponent, kMaxChildren);
        for (int32_t i = 0; i < num; ++i) {
            void* child = children[i];
            // Only this actor's own components, at every depth: an attached actor's are its own.
            if (!child || !R::IsLive(child) || R::OuterOf(child) != actor) continue;
            if (top >= kMaxWalk) return stopAt(WalkBound::PendingStack, kMaxWalk);
            stack[top++] = child;
        }
    }
    const int n = static_cast<int>(out.size());
    stop = OwnWalkStop{WalkBound::None, 0, n, visited, largest};
    return n;
}

// ---- The root's pose, read from memory (AActor::RootComponent, then the root's relative transform) ----
// RelativeLocation and RelativeRotation are the world pose only while the root has no AttachParent.
namespace {

bool    g_poseTried       = false;
bool    g_poseResolved    = false;
int32_t g_rootOff         = -1;  // AActor::RootComponent
int32_t g_relLocOff       = -1;  // USceneComponent::RelativeLocation
int32_t g_relRotOff       = -1;  // USceneComponent::RelativeRotation
int32_t g_attachParentOff = -1;  // USceneComponent::AttachParent

bool EnsurePoseResolved() {
    if (g_poseResolved) return true;
    if (g_poseTried) return false;
    g_poseTried = true;
    if (void* actorCls = R::FindClass(L"Actor")) g_rootOff = R::FindPropertyOffset(actorCls, L"RootComponent");
    if (void* sceneCls = R::FindClass(P::name::SceneComponentClass)) {
        g_relLocOff = R::FindPropertyOffset(sceneCls, L"RelativeLocation");
        g_relRotOff = R::FindPropertyOffset(sceneCls, P::name::RelativeRotationProp);
        g_attachParentOff = R::FindPropertyOffset(sceneCls, L"AttachParent");
    }
    g_poseResolved = g_rootOff >= 0 && g_relLocOff >= 0 && g_relRotOff >= 0 && g_attachParentOff >= 0;
    if (!g_poseResolved)
        UE_LOGW("engine: the root's pose members did not resolve (RootComponent@%d RelativeLocation@%d "
                "RelativeRotation@%d AttachParent@%d) -- the pose is read through the engine",
                g_rootOff, g_relLocOff, g_relRotOff, g_attachParentOff);
    return g_poseResolved;
}

}  // namespace

bool TryGetRootPoseRaw(void* actor, FVector& loc, FRotator& rot) {
    if (!actor || !EnsurePoseResolved()) return false;
    void* root = *reinterpret_cast<void* const*>(static_cast<const char*>(actor) + g_rootOff);
    if (!root || !R::IsLive(root)) return false;
    const char* r = static_cast<const char*>(root);
    if (*reinterpret_cast<void* const*>(r + g_attachParentOff) != nullptr) return false;
    std::memcpy(&loc, r + g_relLocOff, sizeof(loc));
    std::memcpy(&rot, r + g_relRotOff, sizeof(rot));
    return true;
}

bool TryGetRootLocationRaw(void* actor, FVector& loc) {
    FRotator rot{};
    return TryGetRootPoseRaw(actor, loc, rot);
}

}  // namespace ue_wrap::engine

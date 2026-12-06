// ue_wrap/world/shovel_dirt.cpp -- see ue_wrap/world/shovel_dirt.h.

#include "ue_wrap/world/shovel_dirt.h"

#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_physics.h"

#include <cstdint>

namespace ue_wrap::shovel_dirt {
namespace {

namespace E  = ue_wrap::engine;
namespace OI = ue_wrap::object_index;
namespace R  = ue_wrap::reflection;

// The object property `name` of `owner`, by reflection on its own class; null when it is not there or does not read.
void* ObjectField(void* owner, const wchar_t* name) {
    if (!owner || !R::IsLive(owner)) return nullptr;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(owner), name);
    return off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const char*>(owner) + off) : nullptr;
}

}  // namespace

State Read(void* player, Load& out) {
    void* const comp = ObjectField(player, L"wSubmesh");
    if (!comp || !R::IsLive(comp)) return State::Unread;
    void* const mesh = ObjectField(comp, L"StaticMesh");
    if (!mesh) return State::Empty;
    if (!R::IsLive(mesh)) return State::Unread;
    if (!R::NameEquals(R::NameOf(mesh), L"dirtball")) return State::Empty;
    if (!E::TryGetComponentLocation(comp, out.place) || !E::TryGetComponentWorldRotation(comp, out.rot)) return State::Unread;
    return State::Loaded;
}

Spawn SpawnDirtball(const FVector& place, const FRotator& rot, const FVector& vel, void*& ball) {
    ball = nullptr;
    void* const cls = OI::ClassByName(L"prop_dirtball_C");
    if (!cls) return Spawn::NoClass;
    // The begin takes the class's own collision handling (the game passes 0), the finish the same transform.
    void* const actor = E::BeginDeferredSpawn(cls, place, rot, 0);
    if (!actor) return Spawn::NoSpawn;
    if (!E::FinishDeferredSpawn(actor, place, rot)) return Spawn::NoSpawn;   // a failed finish destroys the begun actor
    ball = actor;
    void* const mesh = ObjectField(actor, L"StaticMesh");
    return mesh && E::SetComponentLinearVelocity(mesh, vel.X, vel.Y, vel.Z) ? Spawn::Ok : Spawn::NoMesh;
}

}  // namespace ue_wrap::shovel_dirt

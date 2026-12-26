// ue_wrap/world/world_instances.cpp -- see ue_wrap/world/world_instances.h.
#include "ue_wrap/world/world_instances.h"

#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/sdk_profile_names.h"
#include "ue_wrap/engine/world_identity.h"

namespace ue_wrap::world_instances {
namespace {

namespace R = reflection;
namespace P = profile;

}  // namespace

bool IsTakeable(void* obj, int32_t index, bool actorClass, void* runningWorld) {
    if (!obj) return false;
    if (R::SlotFlags(index) & (R::slot_flags::Dying | R::slot_flags::NotYetReadable)) return false;
    if (R::IsDefaultObject(obj)) return false;
    void* const w = world_identity::WorldOf(obj);
    if (actorClass && !w) return false;
    return !(w && runningWorld && w != runningWorld);
}

bool IsActorClass(void* cls) {
    static void* s_actor = nullptr;  // a native class: loaded once, never re-created
    if (!s_actor) s_actor = object_index::ClassByName(P::name::ActorClass);
    return cls && s_actor && R::IsDescendantOfAny(cls, &s_actor, 1);
}

namespace {

int32_t Fill(const wchar_t* className, bool kind, void** out, int32_t cap) {
    if (!className || !out || cap <= 0) return 0;
    void* cls = object_index::ClassByName(className);
    if (!cls) return 0;
    struct Into {
        void**  out;
        int32_t cap, n;
        bool    actor;
        void*   world;
    } f{out, cap, 0, IsActorClass(cls), world_identity::CurrentWorld()};
    const object_index::InstanceFn take = [](void* ctx, void* obj, int32_t index) {
        Into& f = *static_cast<Into*>(ctx);
        if (f.n < f.cap && IsTakeable(obj, index, f.actor, f.world)) f.out[f.n++] = obj;
    };
    if (kind) object_index::ForEachInstanceOfKind(cls, take, &f);
    else object_index::ForEachInstance(cls, take, &f);
    return f.n;
}

}  // namespace

int32_t Find(const wchar_t* className, void** out, int32_t cap) {
    UE_ASSERT_GAME_THREAD("world_instances::Find");
    return Fill(className, false, out, cap);
}

int32_t FindOfKind(const wchar_t* className, void** out, int32_t cap) {
    UE_ASSERT_GAME_THREAD("world_instances::FindOfKind");
    return Fill(className, true, out, cap);
}

int32_t ForEach(const wchar_t* className, VisitFn fn, void* ctx) {
    UE_ASSERT_GAME_THREAD("world_instances::ForEach");
    if (!className || !fn) return 0;
    void* cls = object_index::ClassByName(className);
    if (!cls) return 0;
    struct Visit {
        VisitFn fn;
        void*   ctx;
        int32_t n;
        bool    actor;
        void*   world;
    } v{fn, ctx, 0, IsActorClass(cls), world_identity::CurrentWorld()};
    object_index::ForEachInstance(cls, [](void* c, void* obj, int32_t index) {
        Visit& v = *static_cast<Visit*>(c);
        if (!IsTakeable(obj, index, v.actor, v.world)) return;
        ++v.n;
        v.fn(v.ctx, obj);
    }, &v);
    return v.n;
}

}  // namespace ue_wrap::world_instances

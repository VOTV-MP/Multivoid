// ue_wrap/engine/object_spawn.cpp -- see ue_wrap/engine/object_spawn.h.

#include "ue_wrap/engine/object_spawn.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"

namespace ue_wrap::object_spawn {
namespace {

namespace R = ue_wrap::reflection;
namespace P = ue_wrap::profile;

// The gameplay statics' CDO and its SpawnObject function, resolved on first use and kept (a miss is asked again).
void* g_gsCdo = nullptr;
void* g_spawnFn = nullptr;

bool Resolve() {
    if (!g_gsCdo) g_gsCdo = R::FindClassDefaultObject(P::name::GameplayStaticsClass);
    if (g_gsCdo && !g_spawnFn) {
        if (void* const cls = R::ClassOf(g_gsCdo)) g_spawnFn = R::FindFunction(cls, P::name::SpawnObjectFn);
    }
    return g_gsCdo && g_spawnFn;
}

}  // namespace

void* SpawnObject(void* objectClass, void* outer) {
    // A ready posts its work: no object is created inside an object_index drain (engine_spawn.cpp says why).
    UE_ASSERT_GAME_THREAD("object_spawn::SpawnObject");
    UE_ASSERT(!object_index::InDrain());
    if (!objectClass || !outer || !Resolve()) return nullptr;
    ParamFrame f(g_spawnFn);
    f.Set<void*>(L"objectClass", objectClass);
    f.Set<void*>(L"Outer", outer);
    if (!Call(g_gsCdo, f)) return nullptr;
    return f.Get<void*>(L"ReturnValue");
}

}  // namespace ue_wrap::object_spawn

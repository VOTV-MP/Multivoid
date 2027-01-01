// ue_wrap/actors/prop_rest.cpp -- see ue_wrap/actors/prop_rest.h.

#include "ue_wrap/actors/prop_rest.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/engine/engine_attach.h"   // IsActorRootBodyAtRest
#include "ue_wrap/engine/engine_physics.h"  // IsComponentSimulatingPhysics, PutComponentToSleep

namespace ue_wrap::prop_rest {

void* RestingMesh(void* propActor) {
    if (!propActor || !prop::IsDescendantOfProp(propActor)) return nullptr;
    void* const mesh = prop::GetStaticMesh(propActor);
    return mesh && engine::IsComponentSimulatingPhysics(mesh) && engine::IsActorRootBodyAtRest(propActor) ? mesh : nullptr;
}

bool SleepAgain(void* propActor, void* mesh) {
    if (!mesh || engine::IsActorRootBodyAtRest(propActor)) return false;
    engine::PutComponentToSleep(mesh);
    return true;
}

}  // namespace ue_wrap::prop_rest

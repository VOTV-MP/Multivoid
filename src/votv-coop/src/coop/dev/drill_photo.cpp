// coop/dev/drill_photo.cpp -- see coop/dev/drill_photo.h.

#include "coop/dev/drill_photo.h"

#include "coop/player/players_registry.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/world_instances.h"

namespace coop::dev {

bool TakeLocalPhoto(bool flash) {
    namespace E = ue_wrap::engine;
    namespace R = ue_wrap::reflection;
    void* gm = nullptr;
    if (ue_wrap::world_instances::Find(L"mainGamemode_C", &gm, 1) < 1) return false;
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!gm || !me || !E::TryGetActorLocation(me, at)) return false;
    ue_wrap::FRotator rot{};
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(gm), L"photo"));
    return f.valid() && f.SetRaw(L"newLocation", &at, sizeof(at)) && f.SetRaw(L"newRotation", &rot, sizeof(rot)) &&
           f.Set<bool>(L"flash", flash) && f.Set<void*>(L"attach", nullptr) && ue_wrap::Call(gm, f);
}

}  // namespace coop::dev

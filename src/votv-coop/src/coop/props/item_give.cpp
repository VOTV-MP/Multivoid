// coop/props/item_give.cpp -- see coop/props/item_give.h.

#include "coop/props/item_give.h"

#include "coop/player/players_registry.h"
#include "coop/props/prop_drop_intent.h"  // NoteClientKeyedDestroy

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <string>

namespace coop::item_give {

Given ToLocalPlayer(const wchar_t* cls) {
    namespace E = ue_wrap::engine;
    void* const local = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    void* const item = local && E::TryGetActorLocation(local, at) ? ue_wrap::item_spawn::Spawn(cls, at) : nullptr;
    if (!item) return Given::NotMade;
    const std::wstring key = ue_wrap::prop::GetInteractableKeyString(item);
    bool taken = false;
    if (E::CallPutObjectInventory2(local, item, true, taken) && taken) return Given::Pocketed;
    coop::prop_drop_intent::NoteClientKeyedDestroy(key);
    return Given::AtFeet;
}

}  // namespace coop::item_give

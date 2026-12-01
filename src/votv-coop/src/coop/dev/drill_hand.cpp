// coop/dev/drill_hand.cpp -- see coop/dev/drill_hand.h.

#include "coop/dev/drill_hand.h"

#include "coop/player/players_registry.h"

#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/engine/engine_mainplayer.h"

namespace coop::dev::drill_hand {

bool TakeIntoHandNow(const wchar_t* item, const wchar_t* cls, const float* fuel) {
    void* p = coop::players::Registry::Get().Local();
    return p && ue_wrap::inventory::WriteHeldItem(item, cls, fuel) && ue_wrap::engine::CallMainPlayerUpdateHold(p);
}

bool ClassListed(const wchar_t* cls, const wchar_t* path) {
    if (ue_wrap::object_index::ClassByName(cls)) return true;
    ue_wrap::asset_load::LoadObjectByPath(path);
    return false;
}

}  // namespace coop::dev::drill_hand

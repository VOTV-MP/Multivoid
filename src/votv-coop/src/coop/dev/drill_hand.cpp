// coop/dev/drill_hand.cpp -- see coop/dev/drill_hand.h.

#include "coop/dev/drill_hand.h"

#include "coop/player/players_registry.h"

#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/engine/engine_mainplayer.h"

namespace coop::dev::drill_hand {

bool TakeIntoHandNow(const wchar_t* item, const wchar_t* cls, const float* fuel, const wchar_t* key) {
    void* p = coop::players::Registry::Get().Local();
    return p && ue_wrap::inventory::WriteHeldItem(item, cls, fuel, key) && ue_wrap::engine::CallMainPlayerUpdateHold(p);
}

void SayListedOnHost(const wchar_t* cls) {
    UE_LOGI("held-class: %ls listed on the host: %s", cls, ue_wrap::object_index::ClassByName(cls) ? "yes" : "no");
}

}  // namespace coop::dev::drill_hand

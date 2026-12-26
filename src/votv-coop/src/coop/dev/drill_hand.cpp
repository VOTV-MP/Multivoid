// coop/dev/drill_hand.cpp -- see coop/dev/drill_hand.h.

#include "coop/dev/drill_hand.h"

#include "coop/player/players_registry.h"

#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_mainplayer.h"

namespace coop::dev::drill_hand {

bool TakeIntoHandNow(const wchar_t* item, const wchar_t* cls, const float* fuel, const wchar_t* key) {
    void* p = coop::players::Registry::Get().Local();
    // An item held already is put away first: its end blanks the hold slot, the one just written included.
    if (p && cls && !ue_wrap::inventory::ReadHeldItemName().empty() &&
        !(ue_wrap::inventory::WriteHeldItem(L"None", nullptr) && ue_wrap::engine::CallMainPlayerUpdateHold(p)))
        return false;
    return p && ue_wrap::inventory::WriteHeldItem(item, cls, fuel, key) && ue_wrap::engine::CallMainPlayerUpdateHold(p);
}

void SayListedOnHost(const wchar_t* cls) {
    UE_LOGI("held-class: %ls listed on the host: %s", cls, ue_wrap::object_index::ClassByName(cls) ? "yes" : "no");
}

bool PressFire(void* player) {
    namespace R = ue_wrap::reflection;
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(player), ue_wrap::profile::name::MainPlayerFireInputEventFn58);
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    return f.valid() && ue_wrap::Call(player, f);
}

}  // namespace coop::dev::drill_hand

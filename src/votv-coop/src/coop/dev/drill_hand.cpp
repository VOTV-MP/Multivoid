// coop/dev/drill_hand.cpp -- see coop/dev/drill_hand.h.

#include "coop/dev/drill_hand.h"

#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/hit_result.h"

namespace coop::dev::drill_hand {

bool TakeIntoHandNow(const wchar_t* item, const wchar_t* cls, const float* fuel, const wchar_t* key) {
    void* p = coop::players::Registry::Get().Local();
    // A full hand is emptied first, as a player's is: the game clears the hand's record when the held item ends
    // (equipDestroyed), so a swap in place would leave the new item in the hand with no record to drop or file it by.
    if (p && cls && coop::hand_item::LocalHandActor() && !TakeIntoHandNow(L"None", nullptr, nullptr, nullptr)) return false;
    return p && ue_wrap::inventory::WriteHeldItem(item, cls, fuel, key) && ue_wrap::engine::CallMainPlayerUpdateHold(p);
}

void SayListedOnHost(const wchar_t* cls) {
    UE_LOGI("held-class: %ls listed on the host: %s", cls, ue_wrap::object_index::ClassByName(cls) ? "yes" : "no");
}

bool SwingAt(void* target, const ue_wrap::FVector& at) {
    namespace R = ue_wrap::reflection;
    void* const me = coop::players::Registry::Get().Local();
    if (!me || !target) return false;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(target), L"addDamage"));
    return f.valid() && f.Set<void*>(L"actor", me) && f.Set<float>(L"damage", 1000.f) &&
           ue_wrap::hit_result::Write(f, L"hit", target, ue_wrap::engine::RootComponentOf(target), at) &&
           ue_wrap::Call(target, f);
}

namespace {

bool FireKey(void* player, const wchar_t* handler) {
    namespace R = ue_wrap::reflection;
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(player), handler);
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    return f.valid() && ue_wrap::Call(player, f);
}

}  // namespace

bool PressFire(void* player) { return FireKey(player, ue_wrap::profile::name::MainPlayerFireInputEventFn58); }

bool ReleaseFire(void* player) { return FireKey(player, ue_wrap::profile::name::MainPlayerFireInputEventFn59); }

}  // namespace coop::dev::drill_hand

// coop/save/new_save_forget.cpp -- see coop/save/new_save_forget.h.

#include "coop/save/new_save_forget.h"

#include "coop/player/player_profile_store.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/save_browser.h"
#include "ue_wrap/engine/save_slots_screen.h"
#include "ue_wrap/facts/function_row.h"

#include <string>
#include <utility>

namespace coop::new_save_forget {
namespace {

namespace GT  = ue_wrap::game_thread;
namespace SSS = ue_wrap::save_slots_screen;

// The slot screen's create-confirm handler: the bound event of its `button_create_1`, which checks the typed name, refuses a name
// that is taken, and writes the new save. (`button_create`, with its own stub, only opens the form.)
UE_FACT_FN(kRowCreateConfirm, "new_save_forget", L"ui_saveSlots_C",
           L"BndEvt__umg_saveSlots_button_create_1_K2Node_ComponentBoundEvent_11_OnButtonClickedEvent__DelegateSignature", Declared);

// What the PRE saw: the full name the confirm will write and whether a save of that name already stood. Game thread; the handler
// runs to its end in one dispatch, so the pair is never interleaved with another.
std::wstring g_slot;
bool         g_existed = false;

void* g_fn = nullptr;   // the stub the observers are registered on, kept to unregister it when the class is unlisted
bool  g_installed = false;

void OnConfirmPre(void* self, void*, void*) {
    g_slot = SSS::NewSlotFullName(self);
    g_existed = !g_slot.empty() && ue_wrap::save_browser::SlotExists(g_slot);
}

void OnConfirmPost(void*, void*, void*) {
    const std::wstring slot = std::move(g_slot);
    g_slot.clear();
    if (slot.empty() || g_existed) return;
    if (!ue_wrap::save_browser::SlotExists(slot)) return;   // refused: an illegal name, a failed save
    coop::player_profile_store::ForgetSlot(slot);
}

bool OnClassReady(void*, void* const* classes) {
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::ResolveOn(kRowCreateConfirm, classes[0]);
    if (!fn) {
        UE_LOGE("new_save_forget: ui_saveSlots_C is loaded and has no create-confirm stub -- a new save keeps what a deleted one "
                "of its name left");
        return false;
    }
    if (!GT::RegisterPreObserver(fn, &OnConfirmPre) || !GT::RegisterPostObserver(fn, &OnConfirmPost)) {
        UE_LOGE("new_save_forget: the observer table refused the create-confirm stub");
        GT::UnregisterObservers(fn.Fn(), &OnConfirmPre);
        return false;
    }
    g_fn = fn.Fn();
    UE_LOGI("new_save_forget: observing the slot screen's create-confirm");
    return true;
}

void OnClassGone(void*) {
    if (g_fn) {
        GT::UnregisterObservers(g_fn, &OnConfirmPre);
        GT::UnregisterObservers(g_fn, &OnConfirmPost);
    }
    g_fn = nullptr;
    g_slot.clear();
}

}  // namespace

void Install() {
    if (g_installed) return;
    g_installed = true;
    static const wchar_t* const kNames[] = {L"ui_saveSlots_C"};
    // Null when the index refused the listener this call: asked again from a later tick.
    if (!ue_wrap::class_ready::Watch(kNames, 1, &OnClassReady, &OnClassGone, nullptr)) g_installed = false;
}

}  // namespace coop::new_save_forget

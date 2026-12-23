// ui/language_notice.cpp -- see ui/language_notice.h.
//
// The slot's click is a bound delegate of the game's widget, so it arrives through ProcessEvent and a post observer sees
// it after the body has set the language, at the main menu too, where nothing holds the script gate.

#include "ui/language_notice.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/notice/hint_feed.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/game_language.h"
#include "ue_wrap/facts/function_row.h"

#include <string>

namespace ui::language_notice {
namespace {

namespace GT = ue_wrap::game_thread;

UE_FACT_FN(kRowSlotClick, "language_notice", L"uicomp_langSlot_C",
           L"BndEvt__Button_90_K2Node_ComponentBoundEvent_0_OnButtonClickedEvent__DelegateSignature", Declared);

void*    g_clickFn = nullptr;   // game thread
uint32_t g_said = 0;            // game thread

void OnSlotClicked(void*, void*, void*) {
    if (!l10n::FollowsGame(coop::config::ResolveString(coop::config_registry::rows::ui_language).c_str())) return;
    if (!l10n::ChangesCatalogue(ue_wrap::game_language::Current())) return;
    if (coop::hint_feed::Say(Line(), coop::hint_feed::Kind::HostNotice)) ++g_said;
}

bool OnSlotClass(void*, void* const* classes) {
    const ue_wrap::facts::Resolved click = ue_wrap::facts::ResolveOn(kRowSlotClick, classes[0]);
    if (!click || !GT::RegisterPostObserver(click, &OnSlotClicked)) {
        UE_LOGE("language_notice: the language slot's click could not be watched -- a pick is not told");
        return false;
    }
    g_clickFn = click.Fn();
    UE_LOGI("language_notice: the language slot's click is watched");
    return true;
}

void OnSlotClassGone(void*) {
    if (g_clickFn) GT::UnregisterObservers(g_clickFn, &OnSlotClicked);
    g_clickFn = nullptr;
}

}  // namespace

const char* Line() { return l10n::T("Multivoid changes to the new language when you restart the game."); }

void Install() {
    GT::Post([] {
        static const wchar_t* const kNames[] = {L"uicomp_langSlot_C"};
        if (!ue_wrap::class_ready::Watch(kNames, 1, &OnSlotClass, &OnSlotClassGone, nullptr))
            UE_LOGE("language_notice: the wait for uicomp_langSlot_C was refused -- a pick is not told");
    });
}

bool Watching() { return g_clickFn != nullptr; }

uint32_t SaidCount() { return g_said; }

}  // namespace ui::language_notice

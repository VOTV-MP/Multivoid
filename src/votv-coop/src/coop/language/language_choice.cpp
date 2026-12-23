// coop/language/language_choice.cpp -- see coop/language/language_choice.h.
//
// The game's language slot says nothing of a pick, but its click is a bound delegate of the game's widget, so it arrives
// through ProcessEvent and a post observer sees it after the body has set the language, at the main menu too, where
// nothing holds the script gate.

#include "coop/language/language_choice.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/subscription/subscriber_list.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/game_language.h"
#include "ue_wrap/facts/function_row.h"

#include <string>

namespace coop::language_choice {
namespace {

namespace GT = ue_wrap::game_thread;
namespace CF = coop::config;
namespace CR = coop::config_registry;

UE_FACT_FN(kRowSlotClick, "language_choice", L"uicomp_langSlot_C",
           L"BndEvt__Button_90_K2Node_ComponentBoundEvent_0_OnButtonClickedEvent__DelegateSignature", Declared);

coop::subscription::SubscriberList<> g_listeners{"language_choice change"};
void* g_clickFn = nullptr;   // game thread

std::string Picked() { return CF::ResolveString(CR::rows::ui_language); }

// The choice made from the row and the game as they stand now, and the surfaces told when it changed. Game thread.
void Apply() {
    const std::string language = Picked();
    const std::string game = l10n::FollowsGame(language.c_str()) ? ue_wrap::game_language::Current() : std::string();
    if (!l10n::Choose(language, game)) return;
    // [dev] The red of the language drill's live arms: the choice is made and no surface hears of it.
    static const bool red = CF::ResolveFlag(CR::rows::l10n_live_red);
    if (!red) g_listeners.Call();
}

void PostApply() { GT::Post(&Apply); }

void OnSlotClicked(void*, void*, void*) { PostApply(); }

bool OnSlotClass(void*, void* const* classes) {
    const ue_wrap::facts::Resolved click = ue_wrap::facts::ResolveOn(kRowSlotClick, classes[0]);
    if (!click || !GT::RegisterPostObserver(click, &OnSlotClicked)) {
        UE_LOGE("language_choice: the language slot's click could not be watched -- a pick in the game's menu is not followed");
        return false;
    }
    g_clickFn = click.Fn();
    UE_LOGI("language_choice: the language slot's click is watched");
    return true;
}

void OnSlotClassGone(void*) {
    if (g_clickFn) GT::UnregisterObservers(g_clickFn, &OnSlotClicked);
    g_clickFn = nullptr;
}

}  // namespace

void OnChange(Listener fn) { g_listeners.Add(fn); }

void Start() {
    // Subscribed before the first read, as the config asks: a set in between is delivered.
    CF::Subscribe(CR::rows::ui_language, &PostApply);
    const std::string language = Picked();
    if (l10n::FollowsGame(language.c_str()))
        PostApply();
    else
        l10n::Choose(language, std::string());   // nothing is built yet, so no surface is told
    GT::Post([] {
        static const wchar_t* const kNames[] = {L"uicomp_langSlot_C"};
        if (!ue_wrap::class_ready::Watch(kNames, 1, &OnSlotClass, &OnSlotClassGone, nullptr))
            UE_LOGE("language_choice: the wait for uicomp_langSlot_C was refused -- a pick in the game's menu is not followed");
    });
}

bool Watching() { return g_clickFn != nullptr; }

}  // namespace coop::language_choice

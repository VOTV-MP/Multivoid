// ui/mod_settings/mod_settings_watch.cpp -- the process-event observers that follow the game's Settings button, the mod's rows and
// the game's Apply, Back and Reset buttons, the skin worn by another surface, and the frame-tail hook that registers the
// observers and reads the meter rows. See
// ui/mod_settings/mod_settings.h.
//
// Every handler below is the target of a widget delegate, which the engine dispatches through ProcessEvent: the always-on detour
// calls a post observer after the Blueprint body, so the script gate is never held for the settings section (a hold taxes every
// Blueprint call of every player, in a session or not). The Binds screen's key rows are the one exception, and have their own
// hold (mod_settings_binds_gate): its button and Back are observed here, as these are. Every callback runs on the game thread, so
// the section, the stage and the events are touched with no lock.

#include "ui/mod_settings/mod_settings.h"

#include "mod_settings_binds_detail.h"
#include "mod_settings_nameplates.h"
#include "mod_settings_place.h"
#include "mod_settings_profile.h"
#include "mod_settings_row_rules.h"

#include "coop/dev/skins_convert_red.h"
#include "coop/player/local_body.h"
#include "ui/data_place_window.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/bound_event.h"
#include "ue_wrap/facts/function_row.h"

#include <chrono>
#include <cstdint>

namespace ui::mod_settings {
namespace detail {
namespace {

namespace GT = ue_wrap::game_thread;
namespace R  = ue_wrap::reflection;
namespace NS = ui::native_screen;

UE_FACT_FN(kMsOpen, "mod_settings", L"ui_menu_C",
           L"BndEvt__button_Settings_K2Node_ComponentBoundEvent_6_OnButtonClickedEvent__DelegateSignature", Declared);
UE_FACT_FN(kMsKey, "mod_settings", L"ui_menu_C", L"OnKeyDown", Declared);
UE_FACT_FN(kMsApply, "mod_settings", L"ui_settings_C",
           L"BndEvt__button_apply_K2Node_ComponentBoundEvent_2_OnButtonClickedEvent__DelegateSignature", Declared);
UE_FACT_FN(kMsExit, "mod_settings", L"ui_settings_C",
           L"BndEvt__button_exit_K2Node_ComponentBoundEvent_0_OnButtonClickedEvent__DelegateSignature", Declared);
UE_FACT_FN(kMsReset, "mod_settings", L"ui_settings_C",
           L"BndEvt__button_reset_K2Node_ComponentBoundEvent_3_OnButtonClickedEvent__DelegateSignature", Declared);
UE_FACT_FN(kMsBinds, "mod_settings", L"ui_settings_C",
           L"BndEvt__button_binds_K2Node_ComponentBoundEvent_6_OnButtonClickedEvent__DelegateSignature", Declared);
UE_FACT_FN(kMsBindsExit, "mod_settings", L"ui_keybinds_C",
           L"BndEvt__button_exit_K2Node_ComponentBoundEvent_0_OnButtonClickedEvent__DelegateSignature", Declared);
UE_FACT_FN(kMsBindsReset, "mod_settings", L"ui_keybinds_C",
           L"BndEvt__ui_keybinds_button_reset_K2Node_ComponentBoundEvent_1_OnButtonClickedEvent__DelegateSignature", Declared);
UE_FACT_FN(kMsSearch, "mod_settings", L"ui_settings_C",
           L"BndEvt__ui_settings_textbox_search_K2Node_ComponentBoundEvent_15_OnEditableTextBoxChangedEvent__DelegateSignature",
           Declared);
UE_FACT_FN(kMsHideAll, "mod_settings", L"ui_settings_C",
           L"BndEvt__ui_settings_Button_93_K2Node_ComponentBoundEvent_16_OnButtonClickedEvent__DelegateSignature", Declared);
UE_FACT_FN(kMsCheck, "mod_settings", L"uicomp_settingsSlot_C",
           L"BndEvt__CheckBox_vres_K2Node_ComponentBoundEvent_1_OnCheckBoxComponentStateChanged__DelegateSignature", Declared);
UE_FACT_FN(kMsFloatSlider, "mod_settings", L"uicomp_settingsSlot_C",
           L"BndEvt__slider_v_flo_K2Node_ComponentBoundEvent_3_OnFloatValueChangedEvent__DelegateSignature", Declared);
UE_FACT_FN(kMsCombo, "mod_settings", L"uicomp_settingsSlot_C",
           L"BndEvt__ui_settingsSlot_comboBox_dropbox_K2Node_ComponentBoundEvent_8_OnSelectionChangedEvent__DelegateSignature",
           Declared);
UE_FACT_FN(kMsText, "mod_settings", L"uicomp_settingsSlot_C",
           L"BndEvt__ui_settingsSlot_textbox_K2Node_ComponentBoundEvent_13_OnEditableTextBoxCommittedEvent__DelegateSignature",
           Declared);
UE_FACT_FN(kMsValueBox, "mod_settings", L"uicomp_settingsSlot_C",
           L"BndEvt__ui_settingsSlot_textbox_value_K2Node_ComponentBoundEvent_4_OnEditableTextBoxCommittedEvent__DelegateSignature",
           Declared);

// ESelectInfo::Direct: a selection made by a call, as the combo's own SetSelectedOption makes. The game's handler for it ignores
// the same value; ours does too, so filling a row stages nothing.
constexpr uint8_t kSelectDirect = 3;

const char* g_failure = nullptr;

// Where the combo handler's SelectionType parameter sits in the frame; read when the observer is registered, and an observer whose
// handler has no such parameter is not registered at all (it would stage every fill).
int32_t g_selectionOff = -1;

// The Settings button of a ui_menu_C was pressed (the main menu's, or the pause menu's own): the handler has run, so the screen the
// menu holds has started and is the one shown. Its rows are added then, once per screen, and filled from the config at every press.
void OnOpenPost(void* self, void* /*function*/, void* /*params*/) {
    binds::OnSettingsMoved("the Settings button was pressed");
    ++Ev().startSeq;
    // The rows that depend on the session follow the config's events from the first press on (a second call is a no-op).
    SubscribeStates();
    void* screen = self ? NS::DonorField(self, L"umg_settings") : nullptr;
    if (!screen) {
        UE_LOGW("%s: the menu %p that opened Settings holds no umg_settings: no sections", kTag, self);
        return;
    }
    Section& s = Sec();
    if (s.built && s.settings.Is(screen)) {
        ShowPage(Page::Game);   // every opening of Settings starts at the game's page
        OnOpen();   // start() copied the game's saved settings in again; our rows are filled from theirs
        profile::OnScreenUp(self);
        return;
    }
    s = Section();
    profile::OnUnmade();
    nameplates::OnUnmade();
    DropStage();
    // The screen collects its rows a moment after it is made; a press that comes before that leaves the sections to the next one.
    if (ue_wrap::field_io::ArrayPropertyNum(screen, L"sliders") <= 0) {
        UE_LOGW("%s: the screen %p had not collected its rows at the press: no sections yet", kTag, screen);
        return;
    }
    const char* why = "";
    if (!Make(screen, &OnChange, &RefreshStates, &why)) {   // the search box's text filters the page that is shown
        g_failure = why;
        UE_LOGE("%s: the sections were not built: %s", kTag, why);
        return;
    }
    g_failure = nullptr;
    OnOpen();
    profile::OnScreenUp(self);
}

void OnRowPost(void* self, void* /*function*/, void* /*params*/) {
    const int i = RowOfSlot(self);
    if (i >= 0) OnChange(static_cast<size_t>(i));   // a negative index is one of the game's own rows
}

void OnComboPost(void* self, void* /*function*/, void* params) {
    const int i = RowOfSlot(self);
    if (i < 0 || !params) return;
    if (static_cast<const uint8_t*>(params)[g_selectionOff] == kSelectDirect) return;
    OnChange(static_cast<size_t>(i));
}

void OnApplyPost(void* self, void* /*function*/, void* /*params*/) {
    if (Sec().settings.Is(self)) OnApply();
}
void OnExitPost(void* self, void* /*function*/, void* /*params*/) {
    binds::OnSettingsMoved("the settings screen's Back was pressed");
    if (!Sec().settings.Is(self)) return;
    profile::OnScreenGone(self);
    OnBack();
}
// A key reached a menu: the game's Escape leaves the settings screen with no Back handler (ui_settings_C.resume ends in the same
// body as the Back button but is called by name inside Blueprint, which no observer sees). The key's own post sees the departure.
void OnKeyPost(void* self, void* /*function*/, void* /*params*/) { profile::OnMenuKey(self); }
// The Binds button of a settings screen, and the Binds screen's own Back: the hold on the script gate is taken and given back.
void OnBindsPost(void* /*self*/, void* /*function*/, void* /*params*/) { binds::OnBindsOpened(BindsObserverMissing()); }
void OnBindsExitPost(void* /*self*/, void* /*function*/, void* /*params*/) { binds::OnBindsExit(); }
void OnBindsResetPost(void* /*self*/, void* /*function*/, void* /*params*/) { binds::OnGameReset(); }
void OnResetPost(void* self, void* /*function*/, void* /*params*/) {
    if (Sec().settings.Is(self)) OnReset();
}
// The game's search box changed, or its Hide all was pressed: the game's handler has run on its own areas and rows. Our rows are
// NOT in the screen's `searchElements`, on purpose: the game walks that array for its "I'm feeling lucky" button and calls
// triggerRandom on every element of it, so rows of ours in it would be given random values (online services, Route (ICE),
// cheats for players). Ours are filtered here with the game's own test instead, in the one state pass.
void OnSearchPost(void* self, void* /*function*/, void* /*params*/) {
    if (Sec().settings.Is(self)) OnSearchChanged();
}
void OnHideAllPost(void* self, void* /*function*/, void* /*params*/) {
    if (Sec().settings.Is(self)) OnHideAll();
}

// The body holds another skin, by whatever surface: the Skin row shows it, and a pick staged over an older one is dropped.
void OnSkinMoved() {
    namespace RedC = coop::dev::skins_convert_red;
    const size_t row = profile::TakeSkinMoved();
    if (row == SIZE_MAX || !Sec().built || !Sec().settings.Get()) return;
    if (HasStaged(row) && profile::StagedPickIsStale(StagedOver(row), profile::SkinRead()) &&
        !RedC::Is(RedC::Arm::StaleApply))
        DropStaged(row);
    if (!HasStaged(row)) FillShown(row);
    ApplyStates();
}

// The player ordered or cancelled a change of folder: both rows read again.
void OnPlacesOrdered() {
    if (!Sec().built || !Sec().settings.Get()) return;
    for (const char* const ident : {"place_files", "place_downloaded"}) Fill(EntryNamed(ident));
}

// One observer: Pending until its class is loaded and the registration is made, then Live, or Dead for good.
enum class State : uint8_t { Pending, Live, Dead };
struct W {
    const ue_wrap::facts::Function& row;
    const char*                     label;
    GT::ProcessEventObserverFn      cb;
    State                           state = State::Pending;
};

W g_w[] = {
    {kMsOpen,        "ui_menu_C.button_Settings",           &OnOpenPost},
    {kMsKey,         "ui_menu_C.OnKeyDown",                 &OnKeyPost},
    {kMsApply,       "ui_settings_C.button_apply",          &OnApplyPost},
    {kMsExit,        "ui_settings_C.button_exit",           &OnExitPost},
    {kMsReset,       "ui_settings_C.button_reset",          &OnResetPost},
    {kMsBinds,       "ui_settings_C.button_binds",          &OnBindsPost},
    {kMsBindsExit,   "ui_keybinds_C.button_exit",           &OnBindsExitPost},
    {kMsBindsReset,  "ui_keybinds_C.button_reset",          &OnBindsResetPost},
    {kMsSearch,      "ui_settings_C.textbox_search",        &OnSearchPost},
    {kMsHideAll,     "ui_settings_C.Button_93",             &OnHideAllPost},
    {kMsCheck,       "uicomp_settingsSlot_C.checkbox",      &OnRowPost},
    {kMsFloatSlider, "uicomp_settingsSlot_C.float slider",  &OnRowPost},
    {kMsCombo,       "uicomp_settingsSlot_C.combo",         &OnComboPost},
    {kMsText,        "uicomp_settingsSlot_C.text box",      &OnRowPost},
    {kMsValueBox,    "uicomp_settingsSlot_C.value box",     &OnRowPost},
};

// The classes are loaded with the game's menu, a little after the mod starts: the registration is tried once a second, at most this
// many times, and what is still unresolved then is dead (said, and the drill's INVALID names it). A class that is not loaded costs
// one walk of the object array, so a try stops at the first one that is missing.
constexpr int64_t kTryEveryMs = 1000;
constexpr int     kMaxTries = 300;

bool        g_installed = false;
int         g_tries = 0;
int64_t     g_nextTryMs = 0;
bool        g_gateLive = false;       // the Binds screen's script-gate watches took
const char* g_gateDead = nullptr;     // the first of them that settled dead, or that was still waiting when the tries ran out

int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void Kill(W& w, const char* why) {
    w.state = State::Dead;
    UE_LOGE("%s: observer '%s' NOT live: %s", kTag, w.label, why);
}

void InstallOne(W& w, void* cls) {
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::ResolveOn(w.row, cls);
    if (!fn) return Kill(w, "the class has no such function");
    if (w.cb == &OnComboPost) {
        g_selectionOff = R::FindParamOffset(fn.Fn(), L"SelectionType");   // deslop: allow raw-string -- a reflected name of the game's own widget, never shown
        if (g_selectionOff < 0) return Kill(w, "the handler has no SelectionType parameter, so a fill could not be told from a choice");
    }
    if (!GT::RegisterPostObserver(fn, w.cb)) return Kill(w, "the observer table is full");
    w.state = State::Live;
    UE_LOGI("%s: observer '%s' live", kTag, w.label);
}

// Asked once per frame tail until every observer has settled; throttled to one try a second and bounded.
void TryInstall() {
    const int64_t now = NowMs();
    if (now < g_nextTryMs) return;
    g_nextTryMs = now + kTryEveryMs;
    ++g_tries;
    if (g_tries == 1) {   // the section's hooks and the rows' own rules go into the shared layer's table, once
        nameplates::Register();
        row_rules::Register();
    }
    bool pending = false;
    for (W& w : g_w) {
        if (w.state != State::Pending) continue;
        void* cls = R::FindClass(w.row.Class());
        if (!cls) {
            pending = true;
            break;
        }
        InstallOne(w, cls);
    }
    if (!pending && !g_gateLive && !g_gateDead) {
        // The observers have settled, so the classes are loaded: the gate's name watches are asked for and resolved.
        const char* dead = "";
        switch (binds::DriveGate(&dead)) {
        case binds::GateState::Pending: pending = true; break;
        case binds::GateState::Live:
            g_gateLive = true;
            UE_LOGI("%s: the Binds screen's script-gate watches are live", kTag);
            break;
        case binds::GateState::Dead:
            g_gateDead = dead;
            UE_LOGE("%s: script-gate watch '%s' NOT live: its class declares no such body", kTag, dead);
            break;
        }
    }
    if (pending && g_tries >= kMaxTries) {
        for (W& w : g_w)
            if (w.state == State::Pending) Kill(w, "its class did not load in the tries given");
        if (!g_gateLive && !g_gateDead) {
            g_gateDead = "the Binds screen's script-gate watches";
            UE_LOGE("%s: %s NOT live: they did not settle in the tries given", kTag, g_gateDead);
        }
        pending = false;
    }
    if (!pending) g_installed = true;
}

// A meter's reading is announced by nobody (the microphone's level is written by the capture thread), so it is read on a
// clock, while the settings screen is up on our page and neither the row's rule nor the search hides the row.
constexpr int64_t kMeterEveryMs = 50;
int64_t g_nextMeterMs = 0;

void FollowMeters() {
    if (!profile::ScreenUp() || PageShown() != Page::Ours) return;
    const int64_t now = NowMs();
    if (now < g_nextMeterMs) return;
    g_nextMeterMs = now + kMeterEveryMs;
    size_t n = 0;
    const Entry* entries = Entries(n);
    for (size_t i = 0; i < n; ++i)
        if (entries[i].kind == Kind::Meter && RowStands(i)) FillMeter(i, false);
}

}  // namespace

const char* BindsObserverMissing() {
    for (const W& w : g_w) {
        const bool relied = &w.row == &kMsBinds || &w.row == &kMsBindsExit || &w.row == &kMsExit || &w.row == &kMsOpen;
        if (relied && w.state != State::Live) return w.label;
    }
    return nullptr;
}

}  // namespace detail

bool PressSettings(void* menu) {
    if (!ue_wrap::engine::CallBoundEvent(menu, detail::kMsOpen.Name())) return false;
    ShowPage(Page::Ours);   // the handler has run: the sections stand, when they could be made
    return true;
}

void OnLanguageChanged() {
    if (Built()) {
        detail::Relabel();
        detail::ForgetApplied();   // the head lines are written again by the pass
        detail::ApplyStates();
    }
    detail::binds::Relabel();
}

void OnFrameTail() {
    if (!detail::g_installed) detail::TryInstall();
    detail::FollowMeters();
}

bool DevSetSearch(const wchar_t* text) {
    void* const screen = Screen();
    void* const box = screen ? ui::native_screen::DonorField(screen, L"textbox_search") : nullptr;
    return box && calls::SetText(box, L"EditableTextBox", L"SetText", L"InText", text) &&  // deslop: allow raw-string -- the drill's typed query, never shown by us
           calls::SetText(screen, L"ui_settings_C", detail::kMsSearch.Name(), L"Text", text);   // deslop: allow raw-string -- the same query, handed to the handler that takes it
}

bool DevPressReset() {
    void* const screen = Screen();
    return screen && ue_wrap::engine::CallBoundEvent(screen, detail::kMsReset.Name());
}

// The lucky button has no fact row of ours: its stub is found by its widget's name, once.
bool DevPressLucky() {
    void* const screen = Screen();
    if (!screen) return false;
    const ue_wrap::engine::BoundEventStub stub =
        ue_wrap::engine::FindBoundEventStub(screen, L"BndEvt__ui_settings_button_lucky", L"OnButtonClickedEvent");
    return stub.matches == 1 && ue_wrap::engine::CallBoundEvent(screen, stub.name.c_str());
}

void InstallProfile() {
    detail::profile::SubscribeSkins();
    coop::local_body::skinMoved.Add(&detail::OnSkinMoved);
    ui::data_place_window::ordered.Add(&detail::OnPlacesOrdered);
}

bool DevPlaceValue(const char* ident, std::wstring& out) {
    void* const text = place::ValueOf(detail::EntryNamed(ident));
    return text && calls::GetText(text, L"TextBlock", L"GetText", out);
}

bool DevPressApply() {
    void* const screen = Screen();
    return screen && ue_wrap::engine::CallBoundEvent(screen, detail::kMsApply.Name());
}

bool DevPressBack() {
    void* const screen = Screen();
    return screen && ue_wrap::engine::CallBoundEvent(screen, detail::kMsExit.Name());
}

WatchState Watches(const char** deadWhich) {
    bool pending = false;
    for (const detail::W& w : detail::g_w) {
        if (w.state == detail::State::Pending) pending = true;
        else if (w.state == detail::State::Dead) {
            *deadWhich = w.label;
            return WatchState::Dead;
        }
    }
    if (detail::g_gateDead) {
        *deadWhich = detail::g_gateDead;
        return WatchState::Dead;
    }
    return pending || !detail::g_gateLive ? WatchState::Pending : WatchState::Live;
}

const char* BuildFailure() { return detail::g_failure; }

}  // namespace ui::mod_settings

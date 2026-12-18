// ui/mod_settings/mod_settings_watch.cpp -- the script-gate post watches that follow the mod's rows and the game's Apply, Back and
// Reset buttons, and the frame-tail hook that registers them and adds the sections to a settings screen that has started. See
// ui/mod_settings/mod_settings.h.
//
// Every callback below runs on the game thread (the VM loop runs the Blueprint handlers there), so the section, the stage and the
// events are touched with no lock. The gate runs only while something holds it, and this feature runs outside a session (the main
// menu): the hold is taken with the first watch and kept for the process.

#include "ui/mod_settings/mod_settings.h"

#include "mod_settings_detail.h"

#include "ui/native_screen.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/facts/function_row.h"
#include "ui/mod_settings/mod_settings_calls.h"

#include <memory>

namespace ui::mod_settings {
namespace detail {
namespace {

namespace SG = ue_wrap::script_gate;

UE_FACT_FN(kMsStart, "mod_settings", L"ui_settings_C", L"start", Declared);
UE_FACT_FN(kMsApply, "mod_settings", L"ui_settings_C",
           L"BndEvt__button_apply_K2Node_ComponentBoundEvent_2_OnButtonClickedEvent__DelegateSignature", Declared);
UE_FACT_FN(kMsExit, "mod_settings", L"ui_settings_C",
           L"BndEvt__button_exit_K2Node_ComponentBoundEvent_0_OnButtonClickedEvent__DelegateSignature", Declared);
UE_FACT_FN(kMsReset, "mod_settings", L"ui_settings_C",
           L"BndEvt__button_reset_K2Node_ComponentBoundEvent_3_OnButtonClickedEvent__DelegateSignature", Declared);
UE_FACT_FN(kMsCheck, "mod_settings", L"uicomp_settingsSlot_C",
           L"BndEvt__CheckBox_vres_K2Node_ComponentBoundEvent_1_OnCheckBoxComponentStateChanged__DelegateSignature", Declared);
UE_FACT_FN(kMsIntSlider, "mod_settings", L"uicomp_settingsSlot_C",
           L"BndEvt__slider_v_res_K2Node_ComponentBoundEvent_0_OnFloatValueChangedEvent__DelegateSignature", Declared);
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
constexpr int     kTagCombo = 0x4D530008;

// A start() is pending its section: the screen started and has not yet collected its rows, or is not yet the shown one.
bool g_pendingBuild = false;
const char* g_failure = nullptr;

// Whether `screen` is the one the gamemode's menu shows (its umg_settings): the main menu's in the menu level, the pause menu's in a
// world.
bool IsShown(void* screen) {
    void* menu = ue_wrap::ui_menu::GamemodeMenu();
    return menu && screen && ui::native_screen::DonorField(menu, L"umg_settings") == screen;
}

void OnStartPost(const SG::Call& c) {
    ++Ev().startSeq;
    if (!c.object) return;
    Section& s = Sec();
    if (s.built && s.settings.Is(c.object)) {
        OnOpen();   // start() copied the game's saved settings in again; our rows are filled from theirs
        return;
    }
    // Another screen started while ours stands: it takes the section over only when ours is gone or it is the shown one.
    if (s.built && s.settings.Get() && !IsShown(c.object)) return;
    s = Section();
    DropStage();
    s.settings.Set(c.object);
    g_pendingBuild = true;
}

void OnRowPost(const SG::Call& c) {
    const int i = RowOfSlot(c.object);
    if (i < 0) return;   // one of the game's own rows
    if (c.tag == kTagCombo) {
        static ue_wrap::reflection::ParamOffset sSelection{L"SelectionType"};  // deslop: allow raw-string -- a reflected name of the game's own widget, never shown
        const int32_t off = sSelection.Of(c.function);
        if (off < 0 || !c.locals || c.locals[off] == kSelectDirect) return;
    }
    OnChange(static_cast<size_t>(i));
}

void OnApplyPost(const SG::Call& c) {
    if (Sec().settings.Is(c.object)) OnApply();
}
void OnExitPost(const SG::Call& c) {
    if (Sec().settings.Is(c.object)) OnBack();
}
void OnResetPost(const SG::Call& c) {
    if (Sec().settings.Is(c.object)) OnReset();
}

// One watch: registered with the gate, then asked each tick until it settles live or dead.
struct W {
    const ue_wrap::facts::Function& row;
    const char*                     label;
    int                             tag;
    SG::PostFn                      post;
    bool                            registered = false;
    bool                            settled = false;
    bool                            live = false;
};

W g_w[] = {
    {kMsStart,       "ui_settings_C.start",                 0x4D530001, &OnStartPost},
    {kMsApply,       "ui_settings_C.button_apply",          0x4D530002, &OnApplyPost},
    {kMsExit,        "ui_settings_C.button_exit",           0x4D530003, &OnExitPost},
    {kMsReset,       "ui_settings_C.button_reset",          0x4D530004, &OnResetPost},
    {kMsCheck,       "uicomp_settingsSlot_C.checkbox",      0x4D530005, &OnRowPost},
    {kMsIntSlider,   "uicomp_settingsSlot_C.int slider",    0x4D530006, &OnRowPost},
    {kMsFloatSlider, "uicomp_settingsSlot_C.float slider",  0x4D530007, &OnRowPost},
    {kMsCombo,       "uicomp_settingsSlot_C.combo",         kTagCombo,  &OnRowPost},
    {kMsText,        "uicomp_settingsSlot_C.text box",      0x4D530009, &OnRowPost},
    {kMsValueBox,    "uicomp_settingsSlot_C.value box",     0x4D53000A, &OnRowPost},
};

std::unique_ptr<SG::Hold> g_hold;
bool g_installed = false;

// The shape of kerfur_seat_probe's InstallWatch: a refused registration is asked again while the gate is not armed.
void InstallOne(W& w) {
    if (w.settled) return;
    if (!w.registered) w.registered = SG::WatchName(w.row, w.tag, nullptr, w.post);
    if (!w.registered) {
        if (SG::IsInstalled()) {
            w.settled = true;
            UE_LOGE("%s: watch '%s' NOT live: the gate refused the registration", kTag, w.label);
        }
        return;
    }
    SG::ResolvePendingNames();
    if (SG::NameWatchLive(w.row, w.tag)) {
        w.settled = true;
        w.live = true;
        UE_LOGI("%s: watch '%s' live", kTag, w.label);
    } else if (SG::NameWatchSettled(w.row, w.tag)) {
        w.settled = true;
        UE_LOGE("%s: watch '%s' NOT live: its name resolved dead", kTag, w.label);
    }
}

// Every watch settled: live, or dead for good. Asked once per frame tail until it is true.
bool InstallAll() {
    if (!g_hold) g_hold = std::make_unique<SG::Hold>("the mod's settings");
    bool all = true;
    for (W& w : g_w) {
        InstallOne(w);
        all = all && w.settled;
    }
    return all;
}

}  // namespace

// The section is added to a settings screen that has started and collected its rows (it does that 0.2 s after it is made), once it
// is the screen the gamemode's menu shows. Nothing announces the end of that wait, so it is asked each frame while a start is
// pending, and not at all otherwise.
void ServiceBuild() {
    if (!g_pendingBuild) return;
    void* settings = Sec().settings.Get();
    if (!settings) {
        g_pendingBuild = false;
        return;
    }
    // A screen that started and is not the shown one (the preload world's, a menu a travel is about to destroy) gets no section; the
    // start of the shown one does.
    if (!IsShown(settings)) return;
    if (calls::TArrayNum(settings, L"sliders") <= 0) return;
    g_pendingBuild = false;
    const char* why = "";
    if (!Make(settings, &why)) {
        g_failure = why;
        UE_LOGE("%s: the sections were not built: %s", kTag, why);
        return;
    }
    OnOpen();
}

}  // namespace detail

void OnFrameTail() {
    if (!detail::g_installed) detail::g_installed = detail::InstallAll();
    detail::ServiceBuild();
}

WatchState Watches(const char** deadWhich) {
    bool pending = false;
    for (const detail::W& w : detail::g_w) {
        if (!w.settled) pending = true;
        else if (!w.live) {
            *deadWhich = w.label;
            return WatchState::Dead;
        }
    }
    return pending ? WatchState::Pending : WatchState::Live;
}

const char* BuildFailure() { return detail::g_failure; }

}  // namespace ui::mod_settings

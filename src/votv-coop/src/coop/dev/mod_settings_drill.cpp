// coop/dev/mod_settings_drill.cpp -- see coop/dev/mod_settings_drill.h. The drill: it opens the game's settings screen, changes one row
// of each kind and presses Apply, Back and Reset with posted mouse messages, and judges what the config holds after each.

#include "coop/dev/mod_settings_drill.h"

#include "mod_settings_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/game_window.h"
#include "coop/dev/posted_click.h"
#include "coop/session/rig_verdict.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_pointer.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

namespace coop::dev::mod_settings_drill {
namespace {

using namespace detail;

namespace R  = ue_wrap::reflection;
namespace U  = ue_wrap::umg;
namespace NS = ui::native_screen;
namespace PC = coop::dev::posted_click;
namespace RV = coop::rig_verdict;
namespace MS = ui::mod_settings;
namespace CR = coop::config_registry;
namespace CF = coop::config;
namespace GW = coop::dev::game_window;
namespace calls = ui::mod_settings::calls;

constexpr const char* kVerdictTag = "mod-settings";

// Every wait of the drill is bounded by this, counted from the step's own start: a step that waits on something that never comes
// ends INVALID and names it. The first step waits for the main menu to be up, which is a boot's worth.
constexpr uint64_t kBoundMs = 60000;
constexpr uint64_t kReadyBoundMs = 240000;
// How long a press of Apply, Back or Reset is given to fire its handler: a click completes on the frames after the release.
constexpr uint64_t kButtonBoundMs = 3000;

// The main menu's Settings button handler, as the engine reflects it.
constexpr const wchar_t* kOpenHandler =
    L"BndEvt__button_Settings_K2Node_ComponentBoundEvent_6_OnButtonClickedEvent__DelegateSignature";

// How long a section is held still for its picture.
constexpr uint64_t kShotHoldMs = 2000;

// The text the text leg types, and where on the slider's width the press lands (a side the row does not already hold).
constexpr const wchar_t* kTyped = L"DrillNick";
constexpr float kSliderLow = 0.2f, kSliderHigh = 0.8f;

// The four rows of the legs, one of each kind. Every row of the section is saved first and written back before the verdict.
enum Slot : int { kCheck = 0, kSlider, kCombo, kText, kSlots };
const CR::Row* RowOfSlot(int s) {
    switch (s) {
    case kCheck:  return CR::rows::ui_chat_skin_changes.row;
    case kSlider: return CR::rows::voice_volume.row;
    case kCombo:  return CR::rows::net_ice.row;
    default:      return CR::rows::net_nick.row;
    }
}

// The row's value as the section reads it (the token the stage compares), and as a reset leaves it.
std::string ConfigToken(int s) {
    char buf[32];
    switch (s) {
    case kCheck:
        return CF::ResolveFlag(CR::rows::ui_chat_skin_changes) ? "1" : "0";
    case kSlider:
        std::snprintf(buf, sizeof(buf), "%.2f", static_cast<double>(CF::ResolveFloat(CR::rows::voice_volume)));
        return buf;
    case kCombo: {
        std::string token;
        return CF::ResolveFailClosed(CR::rows::net_ice, token) == CF::FailClosedRead::Value ? token : std::string();
    }
    default:
        return CF::ResolveString(CR::rows::net_nick);
    }
}
std::string DefaultToken(int s) {
    char buf[32];
    const CR::Row* row = RowOfSlot(s);
    switch (s) {
    case kCheck:  return row->defB ? "1" : "0";
    case kSlider: std::snprintf(buf, sizeof(buf), "%.2f", static_cast<double>(row->defF)); return buf;
    default:      return row->defS ? row->defS : "";
    }
}

// What the four rows' subscribers were told: a set that reaches the row's readers is a set that notified them.
uint32_t g_subs[kSlots];
void OnCheck()  { ++g_subs[kCheck]; }
void OnSlider() { ++g_subs[kSlider]; }
void OnCombo()  { ++g_subs[kCombo]; }
void OnText()   { ++g_subs[kText]; }

enum class Leg { Check, Slider, Combo, Text, Apply, CheckAgain, Back, Reset };
constexpr Leg kLegs[] = {Leg::Check, Leg::Slider, Leg::Combo, Leg::Text, Leg::Apply, Leg::CheckAgain, Leg::Back, Leg::Reset};
constexpr int kLegCount = static_cast<int>(sizeof(kLegs) / sizeof(kLegs[0]));

enum class Step {
    WaitReady, Open, WaitBuilt, Shot, Settle, Down, Up, AfterUp, WaitOpen, WaitPopup, WaitChange, WaitFocus, Typing,
    WaitApply, WaitSubs, WaitBack, Reopen, WaitReopen, WaitReset, Done
};

const char* StepWaits(Step s) {
    switch (s) {
    case Step::WaitReady:  return "the main menu, its settings screen and the watches to be up";
    case Step::Open:       return "the main menu's Settings handler to be called";
    case Step::WaitBuilt:  return "the sections to be added to the settings screen that started";
    case Step::Shot:       return "a section to be scrolled into view for its picture";
    case Step::Settle:     return "the row to be scrolled into view and the posted pointer to be on its control";
    case Step::Down:       return "the button-down message to be posted";
    case Step::Up:         return "the button to read pressed, and the button-up message to be posted";
    case Step::AfterUp:    return "the tick after the button-up";
    case Step::WaitOpen:   return "the combo's list to open under the press";
    case Step::WaitPopup:  return "the click on the popup row to select an option or the list to close";
    case Step::WaitChange: return "the row's own change handler to fire after the press";
    case Step::WaitFocus:  return "the text row to take the keyboard focus";
    case Step::Typing:     return "the typed characters to reach the text row";
    case Step::WaitApply:  return "the settings screen's Apply handler to fire after the press";
    case Step::WaitSubs:   return "the four rows' subscribers to be told";
    case Step::WaitBack:   return "the settings screen's Back handler to fire after the press";
    case Step::Reopen:     return "the main menu's Settings handler to be called again";
    case Step::WaitReopen: return "the settings screen to start again and fill its rows";
    case Step::WaitReset:  return "the settings screen's Reset handler to fire after the press";
    case Step::Done:       return "nothing";
    }
    return "?";
}

enum class Mode { Off, Menu, Pause, Binds, BindsPause, Profile, Headers };

Mode ModeNow() {
    static const Mode m = [] {
        const std::string v = CF::ResolveEnum(CR::rows::mod_settings_drill);
        return v == "menu" ? Mode::Menu : v == "pause" ? Mode::Pause : v == "binds" ? Mode::Binds
             : v == "binds_pause" ? Mode::BindsPause : v == "profile" ? Mode::Profile : v == "headers" ? Mode::Headers : Mode::Off;
    }();
    return m;
}

bool Red() { return RedNow() == RedArm::Back; }

// Game thread only: OnFrameTail is the pump's.
Step     g_step = Step::WaitReady;
uint64_t g_stepMs = 0;
int      g_leg = 0;
bool     g_scrolled = false;        // this leg's scroll request was made
bool     g_cleared = false;         // the text row was emptied before its press
int      g_shotAt = 0;              // the next section to take a picture of
bool     g_shotScrolled = false;
uint64_t g_shotHoldUntil = 0;
float    g_sliderAt = kSliderHigh;
MS::Counts g_before;                // the events seen when the leg's press was posted
std::string g_was[kSlots];          // each row's config value before its change
std::string g_changed[kSlots];      // each row's widget value at its change
PC::Aim  g_aim;
ue_wrap::CachedObjRef g_menu;
std::vector<MS::SavedValue> g_saved;
bool     g_subscribed = false;
bool     g_applyClassOk = false;    // the screen's button of this leg was checked to be a Button
bool     g_buttonChecked = false;   // its enabled state was read and said

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

// The verdict, said at once and once, with the install as the drill found it: the line of the drill's own wording and the rig's.
// The pointer goes back to the OS whatever the verdict.
void Finish(RV::Outcome o, const char* what) {
    ui::native_pointer::Release();
    if (!g_saved.empty()) {
        MS::Restore(g_saved);
        g_saved.clear();
    }
    const char* word = o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID";
    UE_LOGI("%s: VERDICT %s%s%s", kTag, word, what[0] ? " " : "", what);
    RV::Say(kVerdictTag, o, "%s", what);
    Go(Step::Done);
}

void FinishF(RV::Outcome o, const char* fmt, ...) {
    char buf[320];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    Finish(o, buf);
}

Leg LegNow() { return g_leg < kLegCount ? kLegs[g_leg] : Leg::Reset; }

// The slot of a leg that changes a row, -1 for the buttons.
int SlotOf(Leg l) {
    switch (l) {
    case Leg::Check:
    case Leg::CheckAgain: return kCheck;
    case Leg::Slider:     return kSlider;
    case Leg::Combo:      return kCombo;
    case Leg::Text:       return kText;
    default:              return -1;
    }
}

const char* LegName(Leg l) {
    switch (l) {
    case Leg::Check:      return "check";
    case Leg::Slider:     return "slider";
    case Leg::Combo:      return "combo";
    case Leg::Text:       return "text";
    case Leg::Apply:      return "apply";
    case Leg::CheckAgain: return "check (the Back leg)";
    case Leg::Back:       return "back";
    case Leg::Reset:      return "reset";
    }
    return "?";
}

// The screen's own button a leg presses: the ui_settings_C member the Blueprint names it by.
const wchar_t* ButtonMember(Leg l) {
    switch (l) {
    case Leg::Apply: return L"button_apply";
    case Leg::Back:  return L"button_exit";
    case Leg::Reset: return L"button_reset";
    default:         return nullptr;
    }
}

// The widget a leg presses: a row's control, or one of the screen's own buttons.
void* Target(Leg l) {
    const int s = SlotOf(l);
    if (s >= 0) return MS::Control(RowOfSlot(s));
    return NS::DonorField(MS::Screen(), ButtonMember(l));
}

// The widget a leg's press was aimed at, null when it was aimed at a point, which keeps no rect: the slider and the open popup.
void* PressTarget(Leg leg) {
    const bool aimedAtPoint = leg == Leg::Slider || (leg == Leg::Combo && combo::PopupOpen());
    return aimedAtPoint ? nullptr : Target(leg);
}

// The picture of a section: its first row scrolled into view, the line the runner captures the window on, and then a hold with
// nothing posted, so the frame it captures is still. The hold decides no verdict. True once every section has had its turn.
bool ShotsTaken() {
    static const CR::Row* const kFirst[] = {CR::rows::net_nick.row, CR::rows::ui_chat_peer_actions.row, CR::rows::voice_enabled.row,
                                            CR::rows::ui_scale.row};
    static const char* const kName[] = {"settings-profile", "settings-multiplayer", "settings-voice", "settings-interface"};
    constexpr int kShots = static_cast<int>(sizeof(kFirst) / sizeof(kFirst[0]));
    if (g_shotAt >= kShots) return true;
    if (g_shotHoldUntil != 0) {
        if (::GetTickCount64() < g_shotHoldUntil) return false;
        g_shotHoldUntil = 0;
        g_shotScrolled = false;
        ++g_shotAt;
        return g_shotAt >= kShots;
    }
    void* first = MS::Control(kFirst[g_shotAt]);
    if (!g_shotScrolled) {
        g_shotScrolled = U::ScrollWidgetIntoView(MS::Scroll(), first);
        if (!g_shotScrolled) Finish(RV::Outcome::Invalid, "the scroll box did not take the request to show a section");
        return false;
    }
    if (!InView(MS::Scroll(), first)) return false;
    UE_LOGI("rig: SHOT %s", kName[g_shotAt]);
    g_shotHoldUntil = ::GetTickCount64() + kShotHoldMs;
    return false;
}

// What a change of a row must have left: the handler fired for THIS row (another row's event is a mis-aimed press or a late event
// of the leg before, a cause of the drill's and so INVALID), the widget holds the pressed value, and the stage holds it (the red
// arm writes through, so nothing is staged there).
void JudgeChange(Leg leg) {
    const int slot = SlotOf(leg);
    const MS::Counts seen = MS::Seen();
    if (seen.lastChanged != RowOfSlot(slot)) {
        FinishF(RV::Outcome::Invalid, "the %s row's handler fired after the %s was pressed, not the %s row's",
                seen.lastChanged ? seen.lastChanged->key : "?", LegName(leg), RowOfSlot(slot)->key);
        return;
    }
    std::string widget;
    if (!MS::WidgetValue(RowOfSlot(slot), widget)) {
        FinishF(RV::Outcome::Invalid, "the %s row's widget could not be read after its change", RowOfSlot(slot)->key);
        return;
    }
    std::string staged;
    if (!Red() && (!MS::Staged(RowOfSlot(slot), staged) || staged != widget)) {
        FinishF(RV::Outcome::Fail, "the %s row's widget holds '%s' and the stage holds '%s'", RowOfSlot(slot)->key, widget.c_str(),
                MS::Staged(RowOfSlot(slot), staged) ? staged.c_str() : "nothing");
        return;
    }
    UE_LOGI("%s: leg %s ok -- the row %s changed to '%s' (it held '%s')", kTag, LegName(leg), RowOfSlot(slot)->key, widget.c_str(),
            g_was[slot].c_str());
    g_changed[slot] = widget;
    combo::End();
    g_scrolled = false;
    ++g_leg;
    PC::Forget(g_aim);
    Go(Step::Settle);
}

// Leg 1's end, at Apply: each of the four rows holds what its widget held; then, once their subscribers were told, the game's own
// settings are byte-identical.
bool JudgeApply() {
    for (int s = 0; s < kSlots; ++s) {
        const std::string now = ConfigToken(s);
        if (now != g_changed[s]) {
            FinishF(RV::Outcome::Fail, "after Apply the ini holds '%s' for %s, wanted '%s'", now.c_str(), RowOfSlot(s)->key,
                    g_changed[s].c_str());
            return false;
        }
    }
    return true;
}

// Leg 2's end, decided at the Back event and nowhere later: the row the leg changed still holds the value it held before.
void JudgeBack() {
    if (ConfigToken(kCheck) != g_was[kCheck]) {
        Finish(RV::Outcome::Fail, "Back left the changed value in the ini");
        return;
    }
    UE_LOGI("%s: leg back ok -- the ini holds '%s' for %s after Back", kTag, g_was[kCheck].c_str(), RowOfSlot(kCheck)->key);
    Go(Step::Reopen);
}

// Leg 3's end: the check, slider and combo rows read their defaults, in the config and on the widget, and the text row KEPT the
// value Apply wrote (a text row is what the player typed, and Reset leaves it).
void JudgeReset() {
    for (int s = 0; s < kSlots; ++s) {
        const bool kept = s == kText;
        const char* what = kept ? "the value it kept" : "its default";
        const std::string want = kept ? g_changed[s] : DefaultToken(s), now = ConfigToken(s);
        std::string widget;
        if (now != want) {
            FinishF(RV::Outcome::Fail, "after Reset the ini holds '%s' for %s, wanted %s '%s'", now.c_str(),
                    RowOfSlot(s)->key, what, want.c_str());
            return;
        }
        if (!MS::WidgetValue(RowOfSlot(s), widget) || widget != want) {
            FinishF(RV::Outcome::Fail, "after Reset the widget of %s shows '%s', wanted %s '%s'", RowOfSlot(s)->key,
                    widget.c_str(), what, want.c_str());
            return;
        }
    }
    FinishF(RV::Outcome::Pass,
            "a change of a check, a slider, a combo and a text row was staged, written by Apply with its subscriber told, and "
            "left the game's settings byte-identical; Back left the ini as it was and the next open showed it; Reset sent the "
            "check, slider and combo rows to their defaults and kept the text row");
}

// The button of this leg's class, enabled state and press point, said once per button; false when the leg has ended INVALID.
bool CheckButton(Leg leg, void* w, const ue_wrap::FVector2D& tl, const ue_wrap::FVector2D& sz) {
    const wchar_t* member = ButtonMember(leg);
    if (!member) return true;
    if (!g_applyClassOk) {
        if (R::ClassNameOf(w) != L"Button") {
            FinishF(RV::Outcome::Invalid, "the game's %ls is a %ls, not a Button: the screen changed shape", member,
                    calls::Narrow(R::ClassNameOf(w)).c_str());
            return false;
        }
        g_applyClassOk = true;
    }
    if (!g_buttonChecked) {
        g_buttonChecked = true;
        const std::optional<bool> enabled = U::WidgetIsEnabled(w);
        UE_LOGI("%s: button %ls = %p, enabled=%s, rect (%.0f,%.0f) %.0fx%.0f", kTag, member, w,
                enabled ? (*enabled ? "yes" : "no") : "unread", static_cast<double>(tl.X), static_cast<double>(tl.Y),
                static_cast<double>(sz.X), static_cast<double>(sz.Y));
        if (enabled && !*enabled) {
            FinishF(RV::Outcome::Invalid, "the screen's %ls is disabled, so a press cannot fire its handler", member);
            return false;
        }
    }
    return true;
}

// A point outside the window's client area is a geometry that is not the visible layout: nothing pressed there is the control it
// was aimed at.
bool InsideClient(Leg leg) {
    RECT client{};
    HWND win = GW::GameWindow();
    if (!win || !::GetClientRect(win, &client)) {
        Finish(RV::Outcome::Invalid, "the game window's client area could not be read");
        return false;
    }
    if (g_aim.x < 0 || g_aim.y < 0 || g_aim.x >= client.right || g_aim.y >= client.bottom) {
        FinishF(RV::Outcome::Invalid,
                "the %s widget's centre, client pixel (%ld,%ld), lies outside the game window's client area %ldx%ld: its geometry "
                "is not the layout on screen",
                LegName(leg), g_aim.x, g_aim.y, client.right, client.bottom);
        return false;
    }
    return true;
}

// The route to the screen is the game's own: the handler its Settings button is bound to, by the name the engine reflects (the
// blueprint dump omits the K2Node_ part of it), which switches the page, starts the screen and records it as shown.
bool CallOpenHandler() {
    void* menu = g_menu.Get();
    if (!menu) {
        Finish(RV::Outcome::Invalid, "the main menu was destroyed before its Settings handler was called");
        return false;
    }
    void* fn = R::FindFunction(R::ClassOf(menu), kOpenHandler);
    if (!fn) {
        Finish(RV::Outcome::Invalid, "the main menu's class has no function named as the Settings button's handler");
        return false;
    }
    ue_wrap::ParamFrame f(fn);
    if (!f.valid() || !ue_wrap::Call(menu, f)) {
        Finish(RV::Outcome::Invalid, "the call of the main menu's Settings handler was refused");
        return false;
    }
    UE_LOGI("%s: route=handler -- the main menu %p's Settings handler was called; the screen it shows is %p", kTag, menu,
            NS::DonorField(menu, L"umg_settings"));
    return true;
}

// What a leg must find when it presses: the row it changes holds what the drill expects, and the aim of a slider is on the side its
// value is not.
void StartLeg(Leg leg) {
    const int s = SlotOf(leg);
    g_before = MS::Seen();
    if (s < 0) return;
    g_was[s] = ConfigToken(s);
    if (s == kSlider) g_sliderAt = std::strtod(g_was[s].c_str(), nullptr) > 1.5 ? kSliderLow : kSliderHigh;
}

void Tick() {
    if (g_step == Step::Done) return;
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();
    const uint64_t bound = g_step == Step::WaitReady ? kReadyBoundMs : kBoundMs;
    if (::GetTickCount64() - g_stepMs > bound) {
        FinishF(RV::Outcome::Invalid, "timed out waiting for %s (step %d, leg %d)", StepWaits(g_step), static_cast<int>(g_step),
                g_leg);
        return;
    }
    const Leg leg = LegNow();

    if (g_step > Step::WaitBuilt && !MS::Built()) {
        FinishF(RV::Outcome::Invalid, "the settings screen was destroyed while waiting for %s", StepWaits(g_step));
        return;
    }

    switch (g_step) {
    case Step::WaitReady: {
        void* menu = ue_wrap::ui_menu::GamemodeMenu();
        if (!menu || ue_wrap::ui_menu::IsPauseInstance(menu)) return;
        void* settings = NS::DonorField(menu, L"umg_settings");
        if (!settings) return;
        const char* dead = "";
        const MS::WatchState w = MS::Watches(&dead);
        if (w == MS::WatchState::Pending) return;
        if (w == MS::WatchState::Dead) {
            FinishF(RV::Outcome::Invalid, "the watch on %s is dead", dead);
            return;
        }
        if (ue_wrap::field_io::ArrayPropertyNum(settings, L"sliders") <= 0) return;
        if (!g_subscribed) {
            g_subscribed = true;
            CF::Subscribe(CR::rows::ui_chat_skin_changes, &OnCheck);
            CF::Subscribe(CR::rows::voice_volume, &OnSlider);
            CF::Subscribe(CR::rows::net_ice, &OnCombo);
            CF::Subscribe(CR::rows::net_nick, &OnText);
        }
        g_menu.Set(menu);
        MS::DevWriteThrough(Red());
        Go(Step::Open);
        return;
    }

    case Step::Open:
        if (!CallOpenHandler()) return;
        Go(Step::WaitBuilt);
        return;

    case Step::WaitBuilt: {
        if (const char* failure = MS::BuildFailure()) {
            Finish(RV::Outcome::Invalid, failure);
            return;
        }
        if (!MS::Built() || MS::Seen().fill == 0) return;
        g_saved = MS::Snapshot();
        combo::Seed();
        g_subs[kCombo] = 0;   // the seed's own write told the subscriber; only the leg's Apply may count
        game::Baseline(MS::Screen());
        Go(Red() ? Step::Settle : Step::Shot);
        return;
    }

    case Step::Shot:
        if (ShotsTaken()) Go(Step::Settle);
        return;

    case Step::Settle: {
        void* w = Target(leg);
        if (!w) {
            FinishF(RV::Outcome::Invalid, "the %s widget is gone", LegName(leg));
            return;
        }
        const bool popup = leg == Leg::Combo && combo::PopupOpen();
        const bool row = SlotOf(leg) >= 0;
        // The text row is emptied by a call (which raises no handler), so what the press leads to typing is the whole value.
        if (leg == Leg::Text && !g_cleared) {
            g_cleared = true;
            calls::SetText(w, L"EditableTextBox", L"SetText", L"InText", L"");
        }
        if (row && !popup) {
            const char* why = "";
            const Pace pace = scroll::ToTop(MS::Scroll(), w, g_scrolled, LegName(leg), why);
            if (pace == Pace::Invalid) Finish(RV::Outcome::Invalid, why);
            if (pace != Pace::Done) return;
        }
        ue_wrap::FVector2D tl{}, sz{};
        if (!Rect(w, tl, sz)) return;
        if (!CheckButton(leg, w, tl, sz)) return;
        PC::Aimed a;
        if (popup) {
            float px = 0.f, py = 0.f;
            combo::PressPoint(tl, sz, px, py);
            a = PC::AimAtPoint(g_aim, px, py);
        } else if (leg == Leg::Slider) {
            a = PC::AimAtPoint(g_aim, tl.X + sz.X * g_sliderAt, tl.Y + sz.Y * 0.5f);
        } else {
            a = PC::AimAtWidget(g_aim, w);
        }
        switch (a) {
        case PC::Aimed::Wait:     return;
        case PC::Aimed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        case PC::Aimed::Covered:  Finish(RV::Outcome::Invalid, PC::kCoveredText); return;
        case PC::Aimed::On:
            if (!InsideClient(leg)) return;
            Go(Step::Down);
            return;
        }
        return;
    }

    case Step::Down: {
        StartLeg(leg);
        switch (PC::PostDown(g_aim, PressTarget(leg))) {
        case PC::Pressed::Sent:     break;
        case PC::Pressed::Moved:    Go(Step::Settle); return;
        case PC::Pressed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        }
        Go(Step::Up);  // the up is posted once a button reads pressed: a press Slate did not take is aimed and posted again
        return;
    }

    case Step::Up:
        // A leg whose control is no UButton (a slider, a combo, a text row) has no press state: AwaitPress lets it through.
        switch (PC::AwaitPress(g_aim, PressTarget(leg), LegName(leg))) {
        case PC::Landing::Wait:   return;
        case PC::Landing::Lost:   Go(Step::Settle); return;
        case PC::Landing::GaveUp: Finish(RV::Outcome::Invalid, PC::kNeverPressedText); return;
        case PC::Landing::Landed: break;
        }
        if (!PC::PostUp(g_aim)) {
            Finish(RV::Outcome::Invalid, "the game window was not found to post to");
            return;
        }
        Go(Step::AfterUp);
        return;

    case Step::AfterUp:
        switch (leg) {
        case Leg::Check:
        case Leg::Slider:
        case Leg::CheckAgain: Go(Step::WaitChange); return;
        case Leg::Combo:      Go(combo::PopupOpen() ? Step::WaitPopup : Step::WaitOpen); return;
        case Leg::Text:       Go(Step::WaitFocus); return;
        case Leg::Apply:      Go(Step::WaitApply); return;
        case Leg::Back:       Go(Step::WaitBack); return;
        case Leg::Reset:      Go(Step::WaitReset); return;
        }
        return;

    case Step::WaitOpen: {
        const char* why = "";
        const Pace pace = combo::WaitOpen(why);
        if (pace == Pace::Invalid) Finish(RV::Outcome::Invalid, why);
        else if (pace == Pace::Done) Go(Step::Settle);
        return;
    }

    case Step::WaitPopup: {
        if (MS::Seen().change != g_before.change) {
            JudgeChange(leg);
            return;
        }
        const char* why = "";
        if (combo::WaitPopup(why) == Pace::Invalid) Finish(RV::Outcome::Invalid, why);
        return;
    }

    case Step::WaitChange:
        if (MS::Seen().change == g_before.change) return;
        JudgeChange(leg);
        return;

    case Step::WaitFocus: {
        bool focus = false;
        if (!calls::GetBool(MS::Control(RowOfSlot(kText)), L"Widget", L"HasKeyboardFocus", focus)) {
            Finish(RV::Outcome::Invalid, "the text row's keyboard focus could not be read");
            return;
        }
        if (!focus) return;
        for (const wchar_t* p = kTyped; *p; ++p) {
            if (!GW::PostChar(*p)) {
                Finish(RV::Outcome::Invalid, "the game window was not found to post to");
                return;
            }
        }
        Go(Step::Typing);
        return;
    }

    case Step::Typing: {
        std::string text;
        if (!MS::WidgetValue(RowOfSlot(kText), text) || text != calls::Narrow(kTyped)) return;
        if (!GW::PostKeyPress(VK_RETURN)) {
            Finish(RV::Outcome::Invalid, "the game window was not found to post to");
            return;
        }
        Go(Step::WaitChange);
        return;
    }

    case Step::WaitApply: {
        const MS::Counts seen = MS::Seen();
        if (seen.apply == g_before.apply) {
            // A handler that runs does so on the frames right after the release; a press that did not click it ends the leg now.
            // An SButton completes its click only while Slate reads it hovered at the release, and Slate reads hover from the OS
            // cursor, which a posted message does not move.
            if (::GetTickCount64() - g_stepMs > kButtonBoundMs)
                Finish(RV::Outcome::Invalid, "Apply needs the drill cursor (Slate hover): the press was posted on the button's "
                                             "centre and its handler did not fire");
            return;
        }
        if (!JudgeApply()) return;
        g_scrolled = false;
        ++g_leg;
        PC::Forget(g_aim);
        g_buttonChecked = false;
        g_applyClassOk = false;
        Go(Step::WaitSubs);
        return;
    }

    case Step::WaitSubs: {
        for (int s = 0; s < kSlots; ++s)
            if (g_subs[s] == 0) return;
        std::string where;
        const Snap snap = game::Compare(MS::Screen(), "apply", where);
        if (snap == Snap::Unread) {
            Finish(RV::Outcome::Invalid, "the game's settings could not be read at Apply");
            return;
        }
        if (snap == Snap::Changed) {
            FinishF(RV::Outcome::Fail, "the game's settings CHANGED at %s by Apply", where.c_str());
            return;
        }
        UE_LOGI("%s: leg apply ok -- the ini holds the four values, their subscribers were told, the game's settings are unchanged",
                kTag);
        Go(Step::Settle);
        return;
    }

    case Step::WaitBack:
        if (MS::Seen().back == g_before.back) {
            if (::GetTickCount64() - g_stepMs > kButtonBoundMs)
                Finish(RV::Outcome::Invalid, "Back needs the drill cursor (Slate hover): the press was posted on the button's "
                                             "centre and its handler did not fire");
            return;
        }
        JudgeBack();
        return;

    case Step::Reopen:
        g_before = MS::Seen();
        if (!CallOpenHandler()) return;
        Go(Step::WaitReopen);
        return;

    case Step::WaitReopen: {
        std::string widget;
        if (MS::Seen().fill == g_before.fill || !MS::WidgetValue(RowOfSlot(kCheck), widget)) return;
        if (widget != g_was[kCheck]) {
            FinishF(RV::Outcome::Fail, "the next open shows '%s' for %s, not the value '%s' it held", widget.c_str(),
                    RowOfSlot(kCheck)->key, g_was[kCheck].c_str());
            return;
        }
        UE_LOGI("%s: the next open shows '%s' for %s", kTag, widget.c_str(), RowOfSlot(kCheck)->key);
        g_scrolled = false;
        ++g_leg;
        PC::Forget(g_aim);
        g_buttonChecked = false;
        g_applyClassOk = false;
        Go(Step::Settle);
        return;
    }

    case Step::WaitReset:
        if (MS::Seen().reset == g_before.reset) {
            if (::GetTickCount64() - g_stepMs > kButtonBoundMs)
                Finish(RV::Outcome::Invalid, "Reset needs the drill cursor (Slate hover): the press was posted on the button's "
                                             "centre and its handler did not fire");
            return;
        }
        JudgeReset();
        return;

    case Step::Done:
        return;
    }
}

}  // namespace

void OnFrameTail() {
    const Mode mode = ModeNow();
    if (mode == Mode::Off) return;
    if (mode == Mode::Pause) {
        detail::pause::OnFrameTail();
        return;
    }
    if (mode == Mode::Binds || mode == Mode::BindsPause) {
        detail::binds::OnFrameTail(mode == Mode::BindsPause);
        return;
    }
    if (mode == Mode::Profile) {
        detail::profile::OnFrameTail();
        return;
    }
    if (mode == Mode::Headers) {
        detail::headers::OnFrameTail();
        return;
    }
    Tick();
}

namespace detail {
RedArm RedNow() {
    static const RedArm r = [] {
        const std::string v = CF::ResolveEnum(CR::rows::mod_settings_drill_red);
        return v == "back" ? RedArm::Back : v == "binds" ? RedArm::Binds : v == "escape" ? RedArm::Escape : RedArm::Off;
    }();
    return r;
}
}  // namespace detail

}  // namespace coop::dev::mod_settings_drill

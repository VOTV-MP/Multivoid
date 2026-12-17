// coop/dev/settings_section_probe.cpp -- see coop/dev/settings_section_probe.h. The drill: it opens the game's settings
// screen, presses the section's rows and Apply with posted mouse messages, and judges what the watches saw.

#include "coop/dev/settings_section_probe.h"

#include "settings_section_probe_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/game_window.h"
#include "coop/dev/posted_click.h"
#include "coop/session/rig_verdict.h"
#include "ui/native_pointer.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/umg_build.h"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>

namespace coop::dev::settings_section_probe {
namespace {

using namespace detail;

namespace R  = ue_wrap::reflection;
namespace U  = ue_wrap::umg;
namespace NS = ui::native_screen;
namespace PC = coop::dev::posted_click;
namespace RV = coop::rig_verdict;

// Every wait of the drill is bounded by this, counted from the step's own start: a step that waits on something that
// never comes ends INVALID and names it. The first step waits for the main menu to be up, which is a boot's worth.
constexpr uint64_t kBoundMs = 60000;
constexpr uint64_t kReadyBoundMs = 240000;
// How long the Apply press is given to fire its handler: a click completes on the frames after the release.
constexpr uint64_t kApplyBoundMs = 3000;

// The main menu's Settings button handler, as the engine reflects it.
constexpr const wchar_t* kOpenHandler =
    L"BndEvt__button_Settings_K2Node_ComponentBoundEvent_6_OnButtonClickedEvent__DelegateSignature";

// How long the screen is held still for the picture, and where the combo's popup press lands: in combo heights below the
// combo's top, which is the middle of the second row when a row is as tall as the combo.
constexpr uint64_t kShotHoldMs = 3000;
constexpr float kPopupDrop = 2.5f;

// Where on the slider's width the press lands, as a share of it.
constexpr float kSliderAt = 0.8f;

enum class Leg { Check, Slider, Combo, Text, Apply };
constexpr Leg kLegs[] = {Leg::Check, Leg::Slider, Leg::Combo, Leg::Text, Leg::Apply};
constexpr int kLegCount = static_cast<int>(sizeof(kLegs) / sizeof(kLegs[0]));

enum class Step {
    WaitReady, Open, WaitBuilt, Settle, Down, Held, Up, AfterUp, WaitOpen, WaitPopup, WaitChange, Focus,
    WaitApply, Done
};

const char* StepWaits(Step s) {
    switch (s) {
    case Step::WaitReady:  return "the main menu, its settings screen and the three watches to be up";
    case Step::Open:       return "the main menu's Settings handler to be called";
    case Step::WaitBuilt:  return "the section to be added to the settings screen that started";
    case Step::Settle:     return "the row to be scrolled into view and the posted pointer to be on its control";
    case Step::Down:       return "the button-down message to be posted";
    case Step::Held:       return "the game to see the posted button down";
    case Step::Up:         return "the button-up message to be posted";
    case Step::AfterUp:    return "the tick after the button-up";
    case Step::WaitOpen:   return "the combo's list to open under the press";
    case Step::WaitPopup:  return "the click on the popup row to select an option or the list to close";
    case Step::WaitChange: return "the row's own change handler to fire after the press";
    case Step::Focus:      return "the text row's keyboard focus to be read";
    case Step::WaitApply:  return "the settings screen's Apply handler to fire after the press";
    case Step::Done:       return "nothing";
    }
    return "?";
}

enum class Mode { Off, Menu, Pause };

Mode ModeNow() {
    static const Mode m = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::settings_section_probe);
        return v == "menu" ? Mode::Menu : v == "pause" ? Mode::Pause : Mode::Off;
    }();
    return m;
}

bool Red() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::settings_section_probe_red);
    return s;
}

// Game thread only: OnFrameTail is the pump's.
Step     g_step = Step::WaitReady;
uint64_t g_stepMs = 0;
int      g_leg = 0;
int      g_press = 1;               // the check leg's press number: the red arm presses twice at most
bool     g_scrolled = false;        // this leg's scroll request was made
bool     g_shot = false;            // the picture was taken and its hold is over
bool     g_shotScrolled = false;
uint64_t g_shotHoldUntil = 0;
bool     g_comboPopup = false;      // the combo leg's list is open and the press is on its row
bool     g_comboSet = false;        // the combo's option was set through the widget, not clicked
uint32_t g_changeBefore = 0;
uint32_t g_applyBefore = 0;
PC::Aim  g_aim;
ue_wrap::CachedObjRef g_menu;
bool        g_applyClassOk = false;    // the Apply member was checked to be a Button
bool        g_applyChecked = false;    // the Apply button's enabled state was read and said
bool        g_applySaid = false;       // the Apply press point was said
bool        g_buildFailed = false;
const char* g_buildWhy = "";

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

// The verdict, said at once and once: the line of the settings-probe's own wording and the rig's. The pointer goes back to
// the OS whatever the verdict.
void Finish(RV::Outcome o, const char* what) {
    ui::native_pointer::Release();
    const char* word = o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID";
    UE_LOGI("%s: VERDICT %s%s%s", kTag, word, what[0] ? " " : "", what);
    watch::Close();
    RV::Say(kTag, o, "%s", what);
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

Row RowOf(Leg l) {
    switch (l) {
    case Leg::Check:  return kCheck;
    case Leg::Slider: return kSlider;
    case Leg::Combo:  return kCombo;
    case Leg::Text:   return kText;
    case Leg::Apply:  break;
    }
    return kRows;
}

const char* LegName(Leg l) { return l == Leg::Apply ? "apply" : kRowName[RowOf(l)]; }

// The screen's own Apply button: the ui_settings_C member the Blueprint names it by, read through reflection.
constexpr const wchar_t* kApplyMember = L"button_apply";

// The widget a leg presses: a row's control, or the screen's own Apply button.
void* Target(Leg l) {
    Section& s = Sec();
    if (l == Leg::Apply) return NS::DonorField(s.settings.Get(), kApplyMember);
    return s.ctl[RowOf(l)].Get();
}

bool Rect(void* w, ue_wrap::FVector2D& tl, ue_wrap::FVector2D& sz) {
    return w && U::WidgetScreenRect(w, tl, sz) && sz.X >= 1.f && sz.Y >= 1.f;
}

// Whether the widget lies inside the screen's scroll box: a row outside it is not painted, so its rect is a stale one.
bool InView(void* scroll, void* w) {
    ue_wrap::FVector2D stl{}, ssz{}, wtl{}, wsz{};
    if (!Rect(scroll, stl, ssz) || !Rect(w, wtl, wsz)) return false;
    const float cx = wtl.X + wsz.X * 0.5f;
    return cx >= stl.X && cx < stl.X + ssz.X && wtl.Y >= stl.Y && wtl.Y + wsz.Y <= stl.Y + ssz.Y + 1.f;
}

// What a press of the leg must have left in the row's widget; empty when it did, else what is wrong.
std::string WrongValue(Row r, const std::string& v, int press) {
    char buf[96];
    switch (r) {
    case kCheck: {
        const char* want = press == 1 ? "true" : "false";
        if (v == want) return "";
        std::snprintf(buf, sizeof(buf), "holds '%s', wanted '%s'", v.c_str(), want);
        return buf;
    }
    case kSlider: {
        char* end = nullptr;
        const double d = std::strtod(v.c_str(), &end);
        if (end == v.c_str() || d < kSliderMin || d > kSliderMax || d != std::floor(d) || d == kSliderStart) {
            std::snprintf(buf, sizeof(buf), "holds '%s', wanted a whole number of %g..%g other than %g", v.c_str(),
                          static_cast<double>(kSliderMin), static_cast<double>(kSliderMax),
                          static_cast<double>(kSliderStart));
            return buf;
        }
        return "";
    }
    case kCombo: {
        const std::string start = calls::Narrow(kComboOptions[0]);
        if (v != start && (v == calls::Narrow(kComboOptions[1]) || v == calls::Narrow(kComboOptions[2]))) return "";
        std::snprintf(buf, sizeof(buf), "holds '%s', wanted one of the other two options", v.c_str());
        return buf;
    }
    case kText:
    case kRows:
        break;
    }
    return "this row is not judged";
}

// The picture of the section: the last row scrolled into view, the line the runner captures the window on, and then a hold
// of kShotHoldMs with nothing posted, so the frame it captures is still. The hold is event-free on purpose: it is the one wait
// of the drill that is for a picture and judges nothing. True once the hold is over.
bool ShotTaken(Section& sec) {
    if (g_shotHoldUntil != 0) {
        if (::GetTickCount64() < g_shotHoldUntil) return false;
        g_shot = true;
        return true;
    }
    void* last = sec.ctl[kText].Get();
    if (!g_shotScrolled) {
        g_shotScrolled = U::ScrollWidgetIntoView(sec.scroll.Get(), last);
        if (!g_shotScrolled) Finish(RV::Outcome::Invalid, "the scroll box did not take the request to show the section");
        return false;
    }
    if (!InView(sec.scroll.Get(), last)) return false;
    UE_LOGI("rig: SHOT settings-section");
    g_shotHoldUntil = ::GetTickCount64() + kShotHoldMs;
    return false;
}

// The section is added to a settings screen that has started and collected its rows (it does that 0.2 s after it is made);
// the game's settings are the baseline from this moment.
void ServiceBuild() {
    const char* why = "";
    if (build::Service(Red(), &why) == build::Served::Failed) {
        g_buildFailed = true;
        g_buildWhy = why;
    }
}

// M1: whether a setter of the row's own widget raises the handler the row binds to it. Each row is set once to a value other
// than the one it holds, with the drill's own acceptance on so the handler's watch counts it as a change, and set back
// with it off. Not in the red arm, whose checkbox writes the game's settings when it changes. One line per row.
struct SetterProbe {
    Row            row;
    const wchar_t* cls;
    const wchar_t* fn;
    const wchar_t* param;
};
constexpr SetterProbe kSetters[kRows] = {
    {kCheck,  L"CheckBox",        L"SetIsChecked",     L"InIsChecked"},
    {kSlider, L"Slider",          L"SetValue",         L"InValue"},
    {kCombo,  L"ComboBoxString",  L"SetSelectedOption", L"Option"},
    {kText,   L"EditableTextBox", L"SetText",          L"InText"},
};

bool SetRow(Row r, void* ctl, bool other) {
    const SetterProbe& s = kSetters[r];
    switch (r) {
    case kCheck:  return calls::SetBool(ctl, s.cls, s.fn, s.param, other);
    case kSlider: return calls::SetFloat(ctl, s.cls, s.fn, s.param, other ? kSliderStart + 4.f : kSliderStart);
    case kCombo:  return calls::SetString(ctl, s.cls, s.fn, s.param, kComboOptions[other ? 1 : 0]);
    case kText:   return calls::SetText(ctl, s.cls, s.fn, s.param, other ? L"m1" : kTextStart);
    case kRows:   break;
    }
    return false;
}

void MeasureSetters() {
    Events& ev = Ev();
    Section& sec = Sec();
    for (int i = 0; i < kRows; ++i) {
        const Row r = static_cast<Row>(i);
        void* ctl = sec.ctl[r].Get();
        const uint32_t before = ev.changeSeq;
        ev.acceptOurs = true;
        const bool set = ctl && SetRow(r, ctl, true);
        ev.acceptOurs = false;
        const bool raised = ev.changeSeq != before && ev.lastRow == i;
        if (set) {
            SetRow(r, ctl, false);
        }
        UE_LOGI("%s: M1 %s programmatic set raised the handler: %s%s", kTag, kRowName[i], raised ? "yes" : "no",
                set ? "" : " (the set call itself was refused)");
    }
}

// The check's end: the value, then the byte comparison. A decided FAIL is said now.
void JudgeChange(Leg leg) {
    const Events& ev = Ev();
    const Row row = RowOf(leg);
    if (ev.lastRow != row) {
        FinishF(RV::Outcome::Fail, "the %s row's handler fired after the %s was pressed", ev.lastRow >= 0 ? kRowName[ev.lastRow] : "?",
                LegName(leg));
        return;
    }
    const std::string wrong = WrongValue(row, ev.lastValue, g_press);
    if (!wrong.empty()) {
        FinishF(RV::Outcome::Fail, "the %s row's widget %s", LegName(leg), wrong.c_str());
        return;
    }
    if (ev.lastSnap == Snap::Unread) {
        FinishF(RV::Outcome::Invalid, "the game's settings could not be read after the %s row changed", LegName(leg));
        return;
    }
    if (ev.lastSnap == Snap::Changed) {
        // The red arm's end: the checkbox wrote a field of the game's own settingsCopy.
        FinishF(RV::Outcome::Fail, "the game's settings CHANGED at %s after the %s row changed to %s", ev.lastWhere.c_str(),
                LegName(leg), ev.lastValue.c_str());
        return;
    }
    if (Red() && leg == Leg::Check) {
        // The press wrote a value the game's field already held, so nothing differs: press once more, which writes the other.
        if (g_press >= 2) {
            Finish(RV::Outcome::Invalid, "the red arm's checkbox wrote neither value into the game's settings: its index is not a bool field");
            return;
        }
        ++g_press;
        UE_LOGI("%s: red arm -- the first press left the game's settings as they were, pressing the checkbox again", kTag);
        Go(Step::Settle);
        return;
    }
    UE_LOGI("%s: leg %s ok -- the row's handler fired%s, its widget holds %s, the game's settings are unchanged", kTag,
            LegName(leg), ev.lastSet ? " (set, not clicked)" : "", ev.lastValue.c_str());
    if (ev.lastSet) g_comboSet = true;
    g_comboPopup = false;
    ++g_leg;
    g_press = 1;
    g_scrolled = false;
    PC::Forget(g_aim);
    Go(Step::Settle);
}

void Tick() {
    if (g_step == Step::Done) return;
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();
    const uint64_t bound = g_step == Step::WaitReady ? kReadyBoundMs : kBoundMs;
    if (::GetTickCount64() - g_stepMs > bound) {
        FinishF(RV::Outcome::Invalid, "timed out waiting for %s (step %d, leg %d)", StepWaits(g_step),
                static_cast<int>(g_step), g_leg);
        return;
    }
    Events& ev = Ev();
    Section& sec = Sec();
    const Leg leg = g_leg < kLegCount ? kLegs[g_leg] : Leg::Apply;

    if (g_step > Step::WaitBuilt) {
        if (!sec.settings.Get() || !sec.built) {
            FinishF(RV::Outcome::Invalid, "the settings screen was destroyed while waiting for %s", StepWaits(g_step));
            return;
        }
    }

    switch (g_step) {
    case Step::WaitReady: {
        void* menu = ue_wrap::ui_menu::GamemodeMenu();
        if (!menu || ue_wrap::ui_menu::IsPauseInstance(menu)) return;
        void* settings = NS::DonorField(menu, L"umg_settings");
        if (!settings) return;
        const char* dead = "";
        const watch::State w = watch::Poll(&dead);
        if (w == watch::State::Pending) return;
        if (w == watch::State::Dead) {
            FinishF(RV::Outcome::Invalid, "the watch on %s is dead", dead);
            return;
        }
        if (calls::TArrayNum(settings, L"sliders") <= 0) return;
        g_menu.Set(menu);
        Go(Step::Open);
        return;
    }

    case Step::Open: {
        // The route is the game's own: the handler its Settings button is bound to, by the name the engine reflects (the
        // blueprint dump omits the K2Node_ part of it), which switches the page, starts the screen and records it as shown.
        void* menu = g_menu.Get();
        if (!menu) {
            Finish(RV::Outcome::Invalid, "the main menu was destroyed before its Settings handler was called");
            return;
        }
        void* fn = R::FindFunction(R::ClassOf(menu), kOpenHandler);
        if (!fn) {
            Finish(RV::Outcome::Invalid, "the main menu's class has no function named as the Settings button's handler");
            return;
        }
        ue_wrap::ParamFrame f(fn);
        if (!f.valid() || !ue_wrap::Call(menu, f)) {
            Finish(RV::Outcome::Invalid, "the call of the main menu's Settings handler was refused");
            return;
        }
        UE_LOGI("%s: route=handler -- the main menu %p's Settings handler was called; the screen it shows is %p", kTag, menu,
                NS::DonorField(menu, L"umg_settings"));
        Go(Step::WaitBuilt);
        return;
    }

    case Step::WaitBuilt:
        if (g_buildFailed) {
            Finish(RV::Outcome::Invalid, g_buildWhy);
            return;
        }
        if (!sec.built) return;
        if (!Red()) MeasureSetters();
        Go(Step::Settle);
        return;

    case Step::Settle: {
        void* w = Target(leg);
        if (!w) {
            FinishF(RV::Outcome::Invalid, "the %s widget is gone", LegName(leg));
            return;
        }
        if (leg == Leg::Apply && !g_applyClassOk) {
            if (R::ClassNameOf(w) != L"Button") {
                FinishF(RV::Outcome::Invalid, "the game's %ls is a %ls, not a Button: the screen changed shape", kApplyMember,
                        calls::Narrow(R::ClassNameOf(w)).c_str());
                return;
            }
            g_applyClassOk = true;
        }
        if (!g_shot && !ShotTaken(sec)) return;
        const bool popup = leg == Leg::Combo && g_comboPopup;
        if (leg != Leg::Apply && !popup) {
            // The request is held by the scroll box until it can be honoured, so it is made once and the view is read after.
            if (!g_scrolled) {
                g_scrolled = U::ScrollWidgetIntoView(sec.scroll.Get(), w);
                if (!g_scrolled) {
                    FinishF(RV::Outcome::Invalid, "the scroll box did not take the request to show the %s row", LegName(leg));
                }
                return;
            }
            if (!InView(sec.scroll.Get(), w)) return;
        }
        ue_wrap::FVector2D tl{}, sz{};
        if (!Rect(w, tl, sz)) return;
        if (leg == Leg::Apply && !g_applyChecked) {
            g_applyChecked = true;
            const std::optional<bool> enabled = U::WidgetIsEnabled(w);
            UE_LOGI("%s: apply member %ls = %p, enabled=%s, rect (%.0f,%.0f) %.0fx%.0f", kTag, kApplyMember, w,
                    enabled ? (*enabled ? "yes" : "no") : "unread", static_cast<double>(tl.X), static_cast<double>(tl.Y),
                    static_cast<double>(sz.X), static_cast<double>(sz.Y));
            if (enabled && !*enabled) {
                Finish(RV::Outcome::Invalid, "the screen's Apply button (member button_apply) is disabled, so a press cannot "
                                             "fire its handler");
                return;
            }
        }
        PC::Aimed a;
        if (popup) {
            // The open list is a Slate menu under the combo; its rows are no widgets of ours, so the press is aimed by the
            // combo's own geometry: its height stands for a row's, and the point is the middle of the second row.
            a = PC::AimAtPoint(g_aim, tl.X + sz.X * 0.5f, tl.Y + sz.Y * kPopupDrop);
        } else if (leg == Leg::Slider) {
            a = PC::AimAtPoint(g_aim, tl.X + sz.X * kSliderAt, tl.Y + sz.Y * 0.5f);
        } else {
            a = PC::AimAtWidget(g_aim, w);
        }
        switch (a) {
        case PC::Aimed::Wait:     return;
        case PC::Aimed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        case PC::Aimed::On: {
            // A point outside the window's client area is a geometry that is not the visible layout: nothing pressed there
            // is the control it was aimed at.
            RECT client{};
            HWND win = coop::dev::game_window::GameWindow();
            if (!win || !::GetClientRect(win, &client)) {
                Finish(RV::Outcome::Invalid, "the game window's client area could not be read");
                return;
            }
            if (g_aim.x < 0 || g_aim.y < 0 || g_aim.x >= client.right || g_aim.y >= client.bottom) {
                FinishF(RV::Outcome::Invalid,
                        "the %s widget's centre, client pixel (%ld,%ld), lies outside the game window's client area %ldx%ld: its "
                        "geometry is not the layout on screen",
                        LegName(leg), g_aim.x, g_aim.y, client.right, client.bottom);
                return;
            }
            if (leg == Leg::Apply && !g_applySaid) {
                g_applySaid = true;
                UE_LOGI("%s: apply press at the centre of %ls: client pixel (%ld,%ld)", kTag, kApplyMember, g_aim.x, g_aim.y);
            }
            Go(Step::Down);
            return;
        }
        }
        return;
    }

    case Step::Down:
        g_changeBefore = ev.changeSeq;
        g_applyBefore = ev.applySeq;
        if (!PC::PostDown(g_aim)) {
            Finish(RV::Outcome::Invalid, "the game window was not found to post to");
            return;
        }
        Go(Step::Held);
        return;

    case Step::Held:
        // The release edge is a button seen down on one tick and up on a later one.
        if (!ui::native_pointer::LeftDown()) return;
        Go(Step::Up);
        return;

    case Step::Up:
        if (!PC::PostUp(g_aim)) {
            Finish(RV::Outcome::Invalid, "the game window was not found to post to");
            return;
        }
        Go(Step::AfterUp);
        return;

    case Step::AfterUp:
        switch (leg) {
        case Leg::Check:
        case Leg::Slider: Go(Step::WaitChange); return;
        case Leg::Combo:  Go(g_comboPopup ? Step::WaitPopup : Step::WaitOpen); return;
        case Leg::Text:   Go(Step::Focus); return;
        case Leg::Apply:  Go(Step::WaitApply); return;
        }
        return;

    case Step::WaitOpen: {
        bool open = false;
        if (!calls::GetBool(sec.ctl[kCombo].Get(), L"ComboBoxString", L"IsOpen", open)) {
            Finish(RV::Outcome::Invalid, "the combo's open state could not be read");
            return;
        }
        if (!open) return;
        UE_LOGI("%s: the combo's list is open; pressing its second row", kTag);
        g_comboPopup = true;
        Go(Step::Settle);
        return;
    }

    case Step::WaitPopup: {
        if (ev.changeSeq != g_changeBefore) {
            JudgeChange(leg);
            return;
        }
        bool open = true;
        if (!calls::GetBool(sec.ctl[kCombo].Get(), L"ComboBoxString", L"IsOpen", open)) {
            Finish(RV::Outcome::Invalid, "the combo's open state could not be read");
            return;
        }
        if (open) return;
        // The press closed the list and chose nothing: it landed outside every row. The option is set through the combo, which
        // raises the same handler; the CHANGE line of that leg says so.
        UE_LOGI("%s: the press on the popup chose no option and the list closed: setting the option instead", kTag);
        ev.acceptOurs = true;
        const bool set = calls::SetString(sec.ctl[kCombo].Get(), L"ComboBoxString", L"SetSelectedOption", L"Option",
                                          kComboOptions[1]);
        ev.acceptOurs = false;
        if (!set || ev.changeSeq == g_changeBefore) {
            Finish(RV::Outcome::Invalid, "the combo's own set of an option did not fire its change handler");
            return;
        }
        JudgeChange(leg);
        return;
    }

    case Step::WaitChange:
        if (ev.changeSeq == g_changeBefore) return;
        JudgeChange(leg);
        return;

    case Step::Focus: {
        bool focus = false;
        if (!calls::GetBool(sec.ctl[kText].Get(), L"Widget", L"HasKeyboardFocus", focus)) {
            Finish(RV::Outcome::Invalid, "the text row's keyboard focus could not be read");
            return;
        }
        UE_LOGI("%s: TEXT focus=%d", kTag, focus ? 1 : 0);
        ++g_leg;
        g_scrolled = false;
        PC::Forget(g_aim);
        Go(Step::Settle);
        return;
    }

    case Step::WaitApply:
        if (ev.applySeq == g_applyBefore) {
            // A handler that runs does so on the frames right after the release; a press that did not click it ends the leg
            // now. An SButton completes its click only while Slate reads it hovered at the release, and Slate reads hover
            // from the OS cursor, which a posted message does not move.
            if (::GetTickCount64() - g_stepMs > kApplyBoundMs) {
                Finish(RV::Outcome::Invalid, "Apply needs the drill cursor (Slate hover): the press was posted on the button's "
                                             "centre and its handler did not fire");
            }
            return;
        }
        if (ev.applySnap == Snap::Unread) {
            Finish(RV::Outcome::Invalid, "the game's settings could not be read at Apply");
            return;
        }
        if (ev.applySnap == Snap::Changed) {
            Finish(RV::Outcome::Fail, "the game's settings CHANGED by Apply");
            return;
        }
        FinishF(RV::Outcome::Pass,
                "the checkbox, the slider and the combo each fired their own handler with the value their widget holds%s, Apply "
                "fired, and the game's settings stayed byte-identical",
                g_comboSet ? " (the combo was set, not clicked)" : "");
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
    // After the verdict the watches and the hold are gone and nothing is installed or built again.
    if (g_step == Step::Done) return;
    watch::Install();
    ServiceBuild();
    Tick();
}

}  // namespace coop::dev::settings_section_probe

// coop/dev/widget_event_probe.cpp -- see coop/dev/widget_event_probe.h. The probe: a page with a slider and a scroll box, their two
// delegates bound through widget_click, a posted drag and wheel, then our own SetValue and SetScrollOffset.

#include "coop/dev/widget_event_probe.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_cursor.h"
#include "coop/dev/game_window.h"
#include "coop/dev/posted_click.h"
#include "coop/session/rig_verdict.h"
#include "ui/native_pointer.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <optional>
#include <string>

namespace coop::dev::widget_event_probe {
namespace {

namespace R  = ue_wrap::reflection;
namespace U  = ue_wrap::umg;
namespace NS = ui::native_screen;
namespace PC = coop::dev::posted_click;
namespace RV = coop::rig_verdict;
namespace CR = coop::config_registry;
namespace CF = coop::config;
namespace GW = coop::dev::game_window;
namespace WC = ue_wrap::widget_click;

constexpr const char* kTag = "widget-event";
constexpr const wchar_t* kOnValue = L"OnValueChanged";
constexpr const wchar_t* kOnScroll = L"OnUserScrolled";

// Every wait is bounded by this from the step's own start, and a bound only ever ends the run INVALID. The first step waits for the
// main menu, which is a boot's worth.
constexpr uint64_t kBoundMs = 15000;
constexpr uint64_t kReadyBoundMs = 240000;

constexpr int kRows = 30;
constexpr int kWheelSteps = 3;
constexpr float kSliderStart = 0.5f, kSliderPress = 0.2f, kSliderDragTo = 0.7f, kSliderSet = 0.9f;

enum class Mode { Off, On, Red };

Mode ModeNow() {
    static const Mode m = [] {
        const std::string v = CF::ResolveEnum(CR::rows::widget_event_probe);
        return v == "on" ? Mode::On : v == "red" ? Mode::Red : Mode::Off;
    }();
    return m;
}

enum class Step {
    WaitReady, Build, Show, Settle, SlideAim, SlideDown, SlideDrag, SlideUp, SlideJudge, SetValue, SetValueJudge, ScrollAim, Wheel,
    WheelJudge, SetOffset, SetOffsetJudge, Done
};

const char* StepWaits(Step s) {
    switch (s) {
    case Step::WaitReady:      return "the main menu and the drill cursor to be up";
    case Step::Build:          return "the page to be built";
    case Step::Show:           return "the switcher to take the page";
    case Step::Settle:         return "the slider and the scroll box to be laid out";
    case Step::SlideAim:       return "the posted pointer to be on the slider";
    case Step::SlideDown:      return "the button-down message to be posted";
    case Step::SlideDrag:      return "the posted pointer to be dragged along the slider";
    case Step::SlideUp:        return "the button-up message to be posted";
    case Step::SlideJudge:     return "the slider's press to be handled";
    case Step::SetValue:       return "the slider's SetValue call";
    case Step::SetValueJudge:  return "the tick after SetValue";
    case Step::ScrollAim:      return "the posted pointer to be on the scroll box";
    case Step::Wheel:          return "the wheel message to be posted";
    case Step::WheelJudge:     return "the scroll box to move under the wheel";
    case Step::SetOffset:      return "the scroll box's SetScrollOffset call";
    case Step::SetOffsetJudge: return "the scroll box to move under SetScrollOffset";
    case Step::Done:           return "nothing";
    }
    return "?";
}

// Game thread only: OnFrameTail is the pump's.
Step     g_step = Step::WaitReady;
uint64_t g_stepMs = 0;
PC::Aim  g_aim;
ue_wrap::CachedObjRef g_menu, g_root, g_slider, g_scroll;
NS::WindowShell g_shell;
int32_t  g_index = -1, g_prior = -1;
float    g_lo = 0.f, g_hi = 1.f;

// What the handlers saw.
struct Slide { uint32_t count = 0; uint32_t noBuffer = 0; uint32_t outOfRange = 0; float first = 0.f, last = 0.f; };
Slide    g_slide;
uint32_t g_scrollCount = 0, g_scrollNoBuffer = 0;
float    g_scrollLast = 0.f;

// What each leg started from.
float    g_valueBefore = 0.f, g_fractionBefore = 0.f;
uint32_t g_countBefore = 0, g_dragEvents = 0;
int      g_wheelAt = 0;
bool     g_setValueBroadcast = false, g_setOffsetBroadcast = false;
uint32_t g_wheelEvents[kWheelSteps] = {};

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

// Gives the page and the pointer back whatever the verdict.
void Cleanup() {
    ui::native_pointer::Release();
    if (g_slider.Raw()) WC::Unbind(g_slider.Raw());
    if (g_scroll.Raw()) WC::Unbind(g_scroll.Raw());
    void* const menu = g_menu.Get();
    void* const switcher = menu ? NS::DonorField(menu, L"switcher_widgets") : nullptr;
    void* const root = g_root.Get();
    if (switcher && root) {
        const std::optional<int32_t> now = U::SwitcherIndex(switcher);
        if (now && *now == g_index && g_prior >= 0) NS::SetPage(switcher, g_prior);
        U::RemoveChild(switcher, root);
    }
}

void Finish(RV::Outcome o, const char* what) {
    Cleanup();
    const char* word = o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID";
    UE_LOGI("%s: VERDICT %s%s%s", kTag, word, what[0] ? " " : "", what);
    RV::Say(kTag, o, "%s", what);
    Go(Step::Done);
}

void FinishF(RV::Outcome o, const char* fmt, ...) {
    char buf[384];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    Finish(o, buf);
}

// The two handlers: widget_click calls them inside the delegate's dispatch, with the delegate's own buffer (one float at +0).
void OnSlide(void* widget, void* params) {
    if (!g_slider.Is(widget)) return;
    ++g_slide.count;
    if (!params) {
        ++g_slide.noBuffer;
        return;
    }
    const float v = *static_cast<const float*>(params);
    if (g_slide.count == 1) g_slide.first = v;
    g_slide.last = v;
    if (v < g_lo || v > g_hi) ++g_slide.outOfRange;
    if (g_slide.count <= 8) UE_LOGI("%s: OnValueChanged #%u value %.3f", kTag, g_slide.count, double(v));
}

void OnScrolled(void* widget, void* params) {
    if (!g_scroll.Is(widget)) return;
    ++g_scrollCount;
    if (!params) {
        ++g_scrollNoBuffer;
        return;
    }
    g_scrollLast = *static_cast<const float*>(params);
    if (g_scrollCount <= 12) UE_LOGI("%s: OnUserScrolled #%u offset %.2f", kTag, g_scrollCount, double(g_scrollLast));
}

// A widget's rect on screen, a real one (a pixel each way); false when it cannot be read.
bool Rect(void* w, ue_wrap::FVector2D& tl, ue_wrap::FVector2D& sz) {
    return w && U::WidgetScreenRect(w, tl, sz) && sz.X >= 1.f && sz.Y >= 1.f;
}

// A float call on a widget: SetValue(InValue) and GetValue() of the slider.
void* SliderFn(const wchar_t* name) {
    void* const c = R::FindClass(L"Slider");
    return c ? R::FindFunction(c, name) : nullptr;
}

bool SliderSet(float v) {
    static void* fn = nullptr;
    if (!fn) fn = SliderFn(L"SetValue");
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    return f.valid() && f.Set<float>(L"InValue", v) && ue_wrap::Call(g_slider.Get(), f);
}

bool SliderGet(float& out) {
    static void* fn = nullptr;
    if (!fn) fn = SliderFn(L"GetValue");
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid() || !ue_wrap::Call(g_slider.Get(), f)) return false;
    out = f.Get<float>(L"ReturnValue");
    return true;
}

float FloatField(void* w, const wchar_t* name, float otherwise) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(w), name);
    return off >= 0 ? *reinterpret_cast<const float*>(static_cast<const uint8_t*>(w) + off) : otherwise;
}

// One wheel notch down at the held pointer. WM_MOUSEWHEEL carries the cursor in SCREEN pixels, unlike the other mouse messages.
bool PostWheelDown() {
    HWND win = GW::GameWindow();
    POINT p{g_aim.x, g_aim.y};
    if (!win || !::ClientToScreen(win, &p)) return false;
    const short delta = -WHEEL_DELTA;
    return ::PostMessageW(win, WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(delta)), MAKELPARAM(p.x, p.y)) != 0;
}

// A point outside the window's client area is a geometry that is not the visible layout.
bool InsideClient(const char* what) {
    RECT client{};
    HWND win = GW::GameWindow();
    if (!win || !::GetClientRect(win, &client)) {
        Finish(RV::Outcome::Invalid, "the game window's client area could not be read");
        return false;
    }
    if (g_aim.x < 0 || g_aim.y < 0 || g_aim.x >= client.right || g_aim.y >= client.bottom) {
        FinishF(RV::Outcome::Invalid, "the %s point, client pixel (%ld,%ld), lies outside the game window's %ldx%ld client area", what,
                g_aim.x, g_aim.y, client.right, client.bottom);
        return false;
    }
    return true;
}

// Reads the aim's answer; true once the pointer is on.
bool AimDone(PC::Aimed a) {
    switch (a) {
    case PC::Aimed::Wait:     return false;
    case PC::Aimed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return false;
    case PC::Aimed::Covered:  Finish(RV::Outcome::Invalid, PC::kCoveredText); return false;
    case PC::Aimed::On:       return true;
    }
    return false;
}

// The page: a slider and a scroll box of rows in the shell's column, bound, and put on the switcher.
bool BuildPage(void* switcher) {
    if (!NS::BuildWindowShell(switcher, 560.f, 520.f, L"widget event probe", g_shell)) {
        Finish(RV::Outcome::Invalid, "the page's window could not be built");
        return false;
    }
    void* const col = g_shell.column;
    void* const sliderBox = NS::Spawn(L"SizeBox", col);
    void* const slider = sliderBox ? NS::Spawn(L"Slider", sliderBox) : nullptr;
    void* const scrollBox = NS::Spawn(L"SizeBox", col);
    void* const scroll = scrollBox ? NS::Spawn(L"ScrollBox", scrollBox) : nullptr;
    if (!slider || !scroll) {
        Finish(RV::Outcome::Invalid, "the slider or the scroll box could not be made");
        return false;
    }
    U::SetSizeBoxWidth(sliderBox, 480.f);
    U::SetSizeBoxHeight(sliderBox, 40.f);
    U::SetContent(sliderBox, slider);
    NS::AddVFill(col, sliderBox, 0.f, NS::kLeft, NS::kTop);
    U::SetSizeBoxWidth(scrollBox, 480.f);
    U::SetSizeBoxHeight(scrollBox, 300.f);
    U::SetContent(scrollBox, scroll);
    NS::AddVFill(col, scrollBox, 0.f, NS::kLeft, NS::kTop);
    wchar_t text[24];
    for (int i = 0; i < kRows; ++i) {
        std::swprintf(text, sizeof(text) / sizeof(text[0]), L"row %d", i + 1);
        NS::AddText(scroll, text, 22, NS::Text(), NS::kJustLeft, 0.f);
    }
    g_slider.Set(slider);
    g_scroll.Set(scroll);
    g_root.Set(g_shell.root);
    g_lo = FloatField(slider, L"MinValue", 0.f);
    g_hi = FloatField(slider, L"MaxValue", 1.f);
    if (!SliderSet(kSliderStart)) {
        Finish(RV::Outcome::Invalid, "the slider's SetValue did not resolve");
        return false;
    }
    if (ModeNow() == Mode::Red) WC::DevExpectLastSize(kOnValue, 8);
    if (!WC::BindDelegate(slider, kOnValue, &OnSlide)) {
        FinishF(RV::Outcome::Fail, "the bind of the slider's %ls was refused (its [ERROR] line says why)", kOnValue);
        return false;
    }
    if (!WC::BindDelegate(scroll, kOnScroll, &OnScrolled)) {
        FinishF(RV::Outcome::Fail, "the bind of the scroll box's %ls was refused (its [ERROR] line says why)", kOnScroll);
        return false;
    }
    void* const slot = U::AddChild(switcher, g_shell.root);
    g_index = U::IndexOfChild(switcher, g_shell.root);
    const std::optional<int32_t> prior = U::SwitcherIndex(switcher);
    if (!slot || g_index < 0 || !prior) {
        Finish(RV::Outcome::Invalid, "the page could not be placed in the menu's switcher");
        return false;
    }
    g_prior = *prior;
    return true;
}

void Tick() {
    if (g_step == Step::Done) return;
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();
    if (::GetTickCount64() - g_stepMs > (g_step == Step::WaitReady ? kReadyBoundMs : kBoundMs)) {
        FinishF(RV::Outcome::Invalid, "timed out waiting for %s (step %d)", StepWaits(g_step), static_cast<int>(g_step));
        return;
    }
    if (g_step > Step::Build && (!g_slider.Get() || !g_scroll.Get() || !g_menu.Get())) {
        FinishF(RV::Outcome::Invalid, "the page or the menu was destroyed while waiting for %s", StepWaits(g_step));
        return;
    }
    ue_wrap::FVector2D tl{}, sz{};

    switch (g_step) {
    case Step::WaitReady: {
        void* const menu = ue_wrap::ui_menu::GamemodeMenu();
        if (!menu || ue_wrap::ui_menu::IsPauseInstance(menu) || !NS::DonorField(menu, L"umg_settings")) return;
        if (!NS::DonorField(menu, L"switcher_widgets")) return;
        coop::dev::drill_cursor::EnsureInstalled();
        if (!coop::dev::drill_cursor::Installed()) {
            Finish(RV::Outcome::Invalid, "the drill cursor is not installed: run with drill_cursor=1");
            return;
        }
        g_menu.Set(menu);
        Go(Step::Build);
        return;
    }

    case Step::Build:
        if (!BuildPage(NS::DonorField(g_menu.Get(), L"switcher_widgets"))) return;
        Go(Step::Show);
        return;

    case Step::Show: {
        void* const switcher = NS::DonorField(g_menu.Get(), L"switcher_widgets");
        if (!NS::SetPage(switcher, g_index)) {
            Finish(RV::Outcome::Invalid, "the switcher refused the page");
            return;
        }
        Go(Step::Settle);
        return;
    }

    case Step::Settle: {
        void* const switcher = NS::DonorField(g_menu.Get(), L"switcher_widgets");
        const std::optional<int32_t> now = U::SwitcherIndex(switcher);
        if (!now || *now != g_index) return;
        float end = 0.f;
        if (!Rect(g_slider.Get(), tl, sz) || !Rect(g_scroll.Get(), tl, sz)) return;
        if (!U::ScrollOffsetOfEnd(g_scroll.Get(), end) || end < 1.f) return;
        if (!SliderGet(g_valueBefore)) {
            Finish(RV::Outcome::Invalid, "the slider's value could not be read");
            return;
        }
        UE_LOGI("%s: page up -- slider %p range %.2f..%.2f holds %.3f, scroll box %p of %d rows can scroll %.0f", kTag,
                g_slider.Raw(), double(g_lo), double(g_hi), double(g_valueBefore), g_scroll.Raw(), kRows, double(end));
        Go(Step::SlideAim);
        return;
    }

    case Step::SlideAim:
        if (!Rect(g_slider.Get(), tl, sz)) return;
        if (!AimDone(PC::AimAtPoint(g_aim, tl.X + sz.X * kSliderPress, tl.Y + sz.Y * 0.5f)) || !InsideClient("slider")) return;
        g_countBefore = g_slide.count;
        Go(Step::SlideDown);
        return;

    case Step::SlideDown:
        switch (PC::PostDown(g_aim, nullptr)) {
        case PC::Pressed::Sent:     Go(Step::SlideDrag); return;
        case PC::Pressed::Moved:    Go(Step::SlideAim); return;
        case PC::Pressed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        }
        return;

    case Step::SlideDrag:
        if (!Rect(g_slider.Get(), tl, sz)) return;
        if (!AimDone(PC::AimAtPoint(g_aim, tl.X + sz.X * kSliderDragTo, tl.Y + sz.Y * 0.5f))) return;
        Go(Step::SlideUp);
        return;

    case Step::SlideUp:
        if (!PC::PostUp(g_aim)) {
            Finish(RV::Outcome::Invalid, "the game window was not found to post to");
            return;
        }
        Go(Step::SlideJudge);
        return;

    // Decided once the button-up has been handled: every event the drag had is in by then.
    case Step::SlideJudge: {
        if (!PC::ClickHandled(g_aim)) return;
        float now = 0.f;
        if (!SliderGet(now)) {
            Finish(RV::Outcome::Invalid, "the slider's value could not be read after the drag");
            return;
        }
        const uint32_t events = g_slide.count - g_countBefore;
        if (events == 0) {
            if (std::fabs(now - g_valueBefore) > 0.01f)
                FinishF(RV::Outcome::Fail, "the drag moved the slider from %.3f to %.3f and OnValueChanged was never caught",
                        double(g_valueBefore), double(now));
            else
                Finish(RV::Outcome::Invalid, "the drag did not move the slider (the pointer missed it)");
            return;
        }
        if (g_slide.outOfRange > 0 || g_slide.noBuffer > 0) {
            FinishF(RV::Outcome::Fail, "OnValueChanged delivered %u value(s) outside %.2f..%.2f and %u call(s) with no buffer",
                    g_slide.outOfRange, double(g_lo), double(g_hi), g_slide.noBuffer);
            return;
        }
        g_dragEvents = events;
        UE_LOGI("%s: 1. drag: %u OnValueChanged event(s), first %.3f last %.3f, value %.3f -> %.3f, all inside range", kTag, events,
                double(g_slide.first), double(g_slide.last), double(g_valueBefore), double(now));
        Go(Step::SetValue);
        return;
    }

    case Step::SetValue: {
        g_countBefore = g_slide.count;
        if (!SliderSet(kSliderSet)) {
            Finish(RV::Outcome::Invalid, "the slider's SetValue was refused");
            return;
        }
        const uint32_t inCall = g_slide.count - g_countBefore;
        g_setValueBroadcast = inCall > 0;
        UE_LOGI("%s: 2. SetValue(%.2f): %u OnValueChanged event(s) during the call", kTag, double(kSliderSet), inCall);
        Go(Step::SetValueJudge);
        return;
    }

    case Step::SetValueJudge: {
        float now = 0.f;
        if (!SliderGet(now) || std::fabs(now - kSliderSet) > 0.01f) {
            Finish(RV::Outcome::Invalid, "SetValue did not leave the value it was given");
            return;
        }
        const uint32_t after = g_slide.count - g_countBefore;
        g_setValueBroadcast = after > 0;
        UE_LOGI("%s: 2. SetValue: the value reads %.3f; %u event(s) by the next tick -- SetValue %s OnValueChanged", kTag, double(now),
                after, g_setValueBroadcast ? "BROADCASTS" : "does not broadcast");
        Go(Step::ScrollAim);
        return;
    }

    case Step::ScrollAim:
        if (!AimDone(PC::AimAtWidget(g_aim, g_scroll.Get())) || !InsideClient("scroll box")) return;
        Go(Step::Wheel);
        return;

    case Step::Wheel:
        if (!PC::StillOn(g_aim, g_scroll.Get())) {
            Go(Step::ScrollAim);
            return;
        }
        if (!U::ViewOffsetFraction(g_scroll.Get(), g_fractionBefore)) {
            Finish(RV::Outcome::Invalid, "the scroll box's view offset could not be read");
            return;
        }
        g_countBefore = g_scrollCount;
        if (!PostWheelDown()) {
            Finish(RV::Outcome::Invalid, "the game window was not found to post to");
            return;
        }
        Go(Step::WheelJudge);
        return;

    // Decided when the box has moved: the delegate is raised in the same call that moves the offset, so a box that moved with
    // no call counted never will be called.
    case Step::WheelJudge: {
        float now = 0.f;
        if (!U::ViewOffsetFraction(g_scroll.Get(), now)) {
            Finish(RV::Outcome::Invalid, "the scroll box's view offset could not be read");
            return;
        }
        if (now <= g_fractionBefore + 0.0005f) return;
        const uint32_t events = g_scrollCount - g_countBefore;
        if (events == 0) {
            FinishF(RV::Outcome::Fail, "wheel step %d moved the scroll box (view %.4f -> %.4f) and OnUserScrolled was never caught",
                    g_wheelAt + 1, double(g_fractionBefore), double(now));
            return;
        }
        g_wheelEvents[g_wheelAt] = events;
        UE_LOGI("%s: 3. wheel step %d: %u OnUserScrolled event(s), offset %.2f, view %.4f -> %.4f", kTag, g_wheelAt + 1, events,
                double(g_scrollLast), double(g_fractionBefore), double(now));
        Go(++g_wheelAt < kWheelSteps ? Step::Wheel : Step::SetOffset);
        return;
    }

    case Step::SetOffset: {
        float end = 0.f;
        if (!U::ViewOffsetFraction(g_scroll.Get(), g_fractionBefore) || !U::ScrollOffsetOfEnd(g_scroll.Get(), end)) {
            Finish(RV::Outcome::Invalid, "the scroll box's view offset could not be read");
            return;
        }
        g_countBefore = g_scrollCount;
        if (!U::SetScrollOffset(g_scroll.Get(), end)) {
            Finish(RV::Outcome::Invalid, "the scroll box's SetScrollOffset was refused");
            return;
        }
        UE_LOGI("%s: 4. SetScrollOffset(%.0f): %u OnUserScrolled event(s) during the call", kTag, double(end),
                g_scrollCount - g_countBefore);
        Go(Step::SetOffsetJudge);
        return;
    }

    case Step::SetOffsetJudge: {
        float now = 0.f;
        if (!U::ViewOffsetFraction(g_scroll.Get(), now)) {
            Finish(RV::Outcome::Invalid, "the scroll box's view offset could not be read");
            return;
        }
        if (now <= g_fractionBefore + 0.0005f) return;
        const uint32_t after = g_scrollCount - g_countBefore;
        g_setOffsetBroadcast = after > 0;
        UE_LOGI("%s: 4. SetScrollOffset: the box moved (view %.4f -> %.4f); %u event(s) -- SetScrollOffset %s OnUserScrolled", kTag,
                double(g_fractionBefore), double(now), after, g_setOffsetBroadcast ? "BROADCASTS" : "does not broadcast");
        FinishF(RV::Outcome::Pass,
                "a posted drag reached OnValueChanged (%u events, inside %.2f..%.2f) and %d wheel steps reached OnUserScrolled "
                "(%u, %u, %u events); SetValue %s OnValueChanged; SetScrollOffset %s OnUserScrolled",
                g_dragEvents, double(g_lo), double(g_hi), kWheelSteps, g_wheelEvents[0],
                g_wheelEvents[1], g_wheelEvents[2], g_setValueBroadcast ? "broadcasts" : "does not broadcast",
                g_setOffsetBroadcast ? "broadcasts" : "does not broadcast");
        return;
    }

    case Step::Done:
        return;
    }
}

}  // namespace

void OnFrameTail() {
    if (ModeNow() == Mode::Off) return;
    Tick();
}

}  // namespace coop::dev::widget_event_probe

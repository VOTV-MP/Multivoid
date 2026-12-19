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
    WaitReady, Build, Settle, SlideAim, SlideDown, SlideDrag, SlideJudge, SetValue, SetValueJudge, ScrollAim, Wheel, WheelJudge,
    SetOffset, SetOffsetJudge, Done
};

// What each step waits for, in the order of the enum, for the INVALID that a bound ends.
constexpr const char* kStepWaits[] = {
    "the main menu and the drill cursor to be up", "the page to be built and shown", "the slider and the scroll box to be laid out",
    "the posted pointer to be on the slider", "the button-down to be posted", "the pointer to be dragged along the slider",
    "the slider's press to be handled", "the slider's SetValue call", "the tick after SetValue",
    "the posted pointer to be on the scroll box", "the wheel message to be posted", "the scroll box to move under the wheel",
    "the scroll box's SetScrollOffset call", "the scroll box to move under SetScrollOffset", "nothing"};
static_assert(sizeof(kStepWaits) / sizeof(kStepWaits[0]) == static_cast<size_t>(Step::Done) + 1, "one wait per step");
const char* StepWaits(Step s) { return kStepWaits[static_cast<size_t>(s)]; }

// Game thread only: OnFrameTail is the pump's.
Step     g_step = Step::WaitReady;
uint64_t g_stepMs = 0;
PC::Aim  g_aim;
ue_wrap::CachedObjRef g_menu, g_root, g_slider, g_scroll;
NS::WindowShell g_shell;
int32_t  g_index = -1, g_prior = -1;
float    g_lo = 0.f, g_hi = 1.f;

// What the handlers saw.
struct Slide { uint32_t count = 0, noBuffer = 0, outOfRange = 0, dupes = 0; float first = 0.f, last = 0.f; };
Slide    g_slide;
uint32_t g_scrollCount = 0;
float    g_scrollLast = 0.f;

// What each leg started from.
float    g_valueBefore = 0.f, g_fractionBefore = 0.f;
uint32_t g_countBefore = 0, g_dragEvents = 0, g_atUp = 0;
int      g_wheelAt = 0;
bool     g_setValueBroadcast = false, g_setOffsetBroadcast = false, g_held = false;   // g_held: a button-down posted, its up not
uint32_t g_wheelEvents[kWheelSteps] = {};

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

// Gives the button, the pointer and the page back whatever the verdict. A page that was never added to the switcher (a refused
// bind) is only let go: its widgets are unreferenced and the engine collects them.
void Cleanup() {
    if (g_held) PC::PostUp(g_aim);
    g_held = false;
    ui::native_pointer::Release();
    if (g_slider.Raw()) WC::Unbind(g_slider.Raw());
    if (g_scroll.Raw()) WC::Unbind(g_scroll.Raw());
    void* const menu = g_menu.Get();
    void* const switcher = menu ? NS::DonorField(menu, L"switcher_widgets") : nullptr;
    void* const root = g_root.Get();
    if (switcher && root && g_index >= 0) {
        const std::optional<int32_t> now = U::SwitcherIndex(switcher);
        if (now && *now == g_index && g_prior >= 0) NS::SetPage(switcher, g_prior);
        U::RemoveChild(switcher, root);
    }
    g_slider.Reset(), g_scroll.Reset(), g_root.Reset();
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

// A verdict said from a function that answers false.
bool Refuse(RV::Outcome o, const char* what) {
    Finish(o, what);
    return false;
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
    else if (v == g_slide.last) ++g_slide.dupes;
    g_slide.last = v;
    if (v < g_lo || v > g_hi) ++g_slide.outOfRange;
    if (g_slide.count <= 8) UE_LOGI("%s: OnValueChanged #%u value %.3f", kTag, g_slide.count, double(v));
}

void OnScrolled(void* widget, void* params) {
    if (!g_scroll.Is(widget)) return;
    ++g_scrollCount;
    if (!params) return;
    g_scrollLast = *static_cast<const float*>(params);
    if (g_scrollCount <= 12) UE_LOGI("%s: OnUserScrolled #%u offset %.2f", kTag, g_scrollCount, double(g_scrollLast));
}

// A widget's rect on screen, a real one (a pixel each way); false when it cannot be read.
bool Rect(void* w, ue_wrap::FVector2D& tl, ue_wrap::FVector2D& sz) {
    return w && U::WidgetScreenRect(w, tl, sz) && sz.X >= 1.f && sz.Y >= 1.f;
}

// The slider's own SetValue(InValue) and GetValue(): the engine's calls, which a drag does not go through.
bool SliderCall(const wchar_t* name, const float* in, float* out) {
    void* const cls = R::FindClass(L"Slider");
    void* const fn = cls ? R::FindFunction(cls, name) : nullptr;
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid() || (in && !f.Set<float>(L"InValue", *in)) || !ue_wrap::Call(g_slider.Get(), f)) return false;
    if (out) *out = f.Get<float>(L"ReturnValue");
    return true;
}

bool SliderSet(float v) { return SliderCall(L"SetValue", &v, nullptr); }
bool SliderGet(float& out) { return SliderCall(L"GetValue", nullptr, &out); }

float FloatField(void* w, const wchar_t* name, float otherwise) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(w), name);
    return off >= 0 ? *reinterpret_cast<const float*>(static_cast<const uint8_t*>(w) + off) : otherwise;
}

// The scroll box's view offset (a share of its content), or INVALID when it cannot be read.
bool Fraction(float& out) {
    if (U::ViewOffsetFraction(g_scroll.Get(), out)) return true;
    Finish(RV::Outcome::Invalid, "the scroll box's view offset could not be read");
    return false;
}

// One wheel notch down at the held pointer. WM_MOUSEWHEEL carries the cursor in SCREEN pixels, unlike the other mouse messages.
bool PostWheelDown() {
    HWND win = GW::GameWindow();
    POINT p{g_aim.x, g_aim.y};
    if (!win || !::ClientToScreen(win, &p)) return false;
    return ::PostMessageW(win, WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(-WHEEL_DELTA)), MAKELPARAM(p.x, p.y)) != 0;
}

// A point outside the window's client area is a geometry that is not the visible layout.
bool InsideClient(const char* what) {
    RECT client{};
    HWND win = GW::GameWindow();
    const bool read = win && ::GetClientRect(win, &client);
    if (read && g_aim.x >= 0 && g_aim.y >= 0 && g_aim.x < client.right && g_aim.y < client.bottom) return true;
    FinishF(RV::Outcome::Invalid, "the %s point (client pixel %ld,%ld) is outside the game window's client area, or it could not be read",
            what, g_aim.x, g_aim.y);
    return false;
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
    if (!NS::BuildWindowShell(switcher, 560.f, 520.f, L"widget event probe", g_shell))
        return Refuse(RV::Outcome::Invalid, "the page's window could not be built");
    void* const col = g_shell.column;
    void* const sliderBox = NS::Spawn(L"SizeBox", col);
    void* const slider = sliderBox ? NS::Spawn(L"Slider", sliderBox) : nullptr;
    void* const scrollBox = NS::Spawn(L"SizeBox", col);
    void* const scroll = scrollBox ? NS::Spawn(L"ScrollBox", scrollBox) : nullptr;
    if (!slider || !scroll) return Refuse(RV::Outcome::Invalid, "the slider or the scroll box could not be made");
    const auto place = [col](void* box, void* child, float height) {
        U::SetSizeBoxWidth(box, 480.f);
        U::SetSizeBoxHeight(box, height);
        U::SetContent(box, child);
        NS::AddVFill(col, box, 0.f, NS::kLeft, NS::kTop);
    };
    place(sliderBox, slider, 40.f);
    place(scrollBox, scroll, 300.f);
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
    if (!SliderSet(kSliderStart)) return Refuse(RV::Outcome::Invalid, "the slider's SetValue did not resolve");
    if (ModeNow() == Mode::Red) WC::DevExpectLastSize(kOnValue, 8);
    if (!WC::BindDelegate(slider, kOnValue, &OnSlide)) {
        const bool bySignature = WC::SignatureRefused(kOnValue);
        if (ModeNow() == Mode::Red && !bySignature)
            return Refuse(RV::Outcome::Invalid, "the red's bind was refused, but not by the signature check: it proves nothing");
        FinishF(RV::Outcome::Fail, "the bind of the slider's %ls was refused %s", kOnValue,
                bySignature ? "by its signature check: the live signature is not the layout the handler reads"
                            : "(not by the signature check; its [ERROR] line says why)");
        return false;
    }
    if (!WC::BindDelegate(scroll, kOnScroll, &OnScrolled))
        return Refuse(RV::Outcome::Fail, "the bind of the scroll box's OnUserScrolled was refused (its [ERROR] line says why)");
    void* const slot = U::AddChild(switcher, g_shell.root);
    g_index = U::IndexOfChild(switcher, g_shell.root);
    const std::optional<int32_t> prior = U::SwitcherIndex(switcher);
    if (!slot || g_index < 0 || !prior) return Refuse(RV::Outcome::Invalid, "the page could not be placed in the menu's switcher");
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

    case Step::Build: {
        void* const switcher = NS::DonorField(g_menu.Get(), L"switcher_widgets");
        if (!BuildPage(switcher)) return;
        if (!NS::SetPage(switcher, g_index)) Finish(RV::Outcome::Invalid, "the switcher refused the page");
        else Go(Step::Settle);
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
        case PC::Pressed::Sent:     g_held = true; Go(Step::SlideDrag); return;
        case PC::Pressed::Moved:    Go(Step::SlideAim); return;
        case PC::Pressed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        }
        return;

    case Step::SlideDrag:
        if (!Rect(g_slider.Get(), tl, sz)) return;
        if (!AimDone(PC::AimAtPoint(g_aim, tl.X + sz.X * kSliderDragTo, tl.Y + sz.Y * 0.5f))) return;
        g_atUp = g_slide.count;
        g_held = false;
        if (PC::PostUp(g_aim)) Go(Step::SlideJudge);
        else Finish(RV::Outcome::Invalid, "the game window was not found to post to");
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
        UE_LOGI("%s: 1. drag: %u OnValueChanged event(s) (%u by the press and the drag, %u by the release; %u repeated the value "
                "before it), first %.3f last %.3f, value %.3f -> %.3f, all inside range", kTag, events, g_atUp - g_countBefore,
                g_slide.count - g_atUp, g_slide.dupes, double(g_slide.first), double(g_slide.last), double(g_valueBefore),
                double(now));
        Go(Step::SetValue);
        return;
    }

    case Step::SetValue: {
        g_countBefore = g_slide.count;
        if (!SliderSet(kSliderSet)) {
            Finish(RV::Outcome::Invalid, "the slider's SetValue was refused");
            return;
        }
        UE_LOGI("%s: 2. SetValue(%.2f): %u event(s) during the call", kTag, double(kSliderSet), g_slide.count - g_countBefore);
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

    // By geometry, not hover: a wheel over a row bubbles up to the box, which reads unhovered under its rows; its moving is the judge.
    case Step::ScrollAim:
        if (!Rect(g_scroll.Get(), tl, sz)) return;
        if (!AimDone(PC::AimAtPoint(g_aim, tl.X + sz.X * 0.5f, tl.Y + sz.Y * 0.5f)) || !InsideClient("scroll box")) return;
        Go(Step::Wheel);
        return;

    case Step::Wheel:
        if (!Fraction(g_fractionBefore)) return;
        g_countBefore = g_scrollCount;
        if (!PostWheelDown()) {
            Finish(RV::Outcome::Invalid, "the game window was not found to post to");
            return;
        }
        Go(Step::WheelJudge);
        return;

    // Decided when the box has moved: the delegate is raised in the call that moves the offset, so a missing event never comes.
    case Step::WheelJudge: {
        float now = 0.f;
        if (!Fraction(now) || now <= g_fractionBefore + 0.0005f) return;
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
        if (!Fraction(g_fractionBefore)) return;
        if (!U::ScrollOffsetOfEnd(g_scroll.Get(), end)) {
            Finish(RV::Outcome::Invalid, "the scroll box's end offset could not be read");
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
        if (!Fraction(now) || now <= g_fractionBefore + 0.0005f) return;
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

    case Step::Done: return;
    }
}

}  // namespace

void OnFrameTail() {
    if (ModeNow() == Mode::Off) return;
    Tick();
}

}  // namespace coop::dev::widget_event_probe

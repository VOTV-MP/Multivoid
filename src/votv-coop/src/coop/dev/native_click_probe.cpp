// coop/dev/native_click_probe.cpp -- see coop/dev/native_click_probe.h for WHY.
//
// The bound arm binds three of the button's delegates, each to its own native function of the widget class, the
// pause-menu probe's measured candidates (pause_menu_probe_bind.cpp): OnPressed to InvalidateLayoutAndVolatility,
// OnReleased to ResetCursor, OnClicked to ForceLayoutPrepass. Each has its own interceptor, which counts a call on our
// button and swallows it; a call on any other widget passes through and is counted as `foreign`, so a target that is
// not silent shows in the line.
//
// The box_events and box_escape arms bind a text box's OnTextChanged and OnTextCommitted the same way (to
// InvalidateLayoutAndVolatility and ForceLayoutPrepass) and read the delegate's own parameter buffer in the interceptor:
// the FText at +0 and, for the commit, the method byte at +kFTextSize. box_events types and then posts Enter; box_escape
// types and then posts Escape.

// The hover arm binds a button's OnHovered and OnUnhovered through ue_wrap/engine/widget_click (the production catcher,
// not this probe's own interceptors) and moves the held pointer onto the button and off it, kClicks times.

#include "coop/dev/native_click_probe.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/bound_delegate.h"
#include "coop/dev/drill_cursor.h"
#include "coop/dev/game_window.h"
#include "coop/dev/native_click_probe_aim.h"
#include "coop/dev/posted_click.h"
#include "ui/native_pointer.h"
#include "ui/server_browser_surface.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/object_spawn.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::native_click_probe {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace OS = ue_wrap::object_spawn;
namespace U  = ue_wrap::umg;
namespace F  = ue_wrap::facts;
namespace GT = ue_wrap::game_thread;
namespace FT = ue_wrap::ftext_utils;
namespace BD = coop::dev::bound_delegate;
namespace PC = coop::dev::posted_click;
namespace WC = ue_wrap::widget_click;
namespace AIM = coop::dev::native_click_probe_aim;

UE_FACT_FN(kRowPressed, "native_click_probe", L"Widget", L"InvalidateLayoutAndVolatility", Declared);
UE_FACT_FN(kRowReleased, "native_click_probe", L"Widget", L"ResetCursor", Declared);
UE_FACT_FN(kRowClicked, "native_click_probe", L"Widget", L"ForceLayoutPrepass", Declared);

constexpr int kClicks = 5;
// The aim is bounded: past it the arm is INVALID.
constexpr int kBound = 300;
constexpr int kSettleTicks = 8;
constexpr wchar_t kTyped[] = L"MV";
constexpr wchar_t kTypedEscape[] = L"Q";

enum class Arm : int { Bound = 0, Unbound = 1, BoxClick = 2, BoxEvents = 3, BoxEscape = 4, Hover = 5, Aim = 6 };
constexpr int kArmCount = 7;
const char* const kArmName[kArmCount] = {"bound", "unbound", "box_click", "box_events", "box_escape", "hover", "aim"};
// Each arm runs twice, the button arms first: the first widget a process adds to the panel has been seen never to
// lay out (the text-box ladder's first box, this probe's first run), so an arm keeps its last VALID reading. The aim arm
// runs once, last: it presses at points that may miss its own button, so nothing is left to run after it.
constexpr int kOrder[] = {0, 1, 2, 3, 4, 5, 0, 1, 2, 3, 4, 5, 6};
constexpr int kStepCount = static_cast<int>(sizeof(kOrder) / sizeof(kOrder[0]));

enum class Phase { Idle, Build, Aim, Down, Up, Settle, Typed, Keyed, HoverOn, HoverOff, AimArm, Done };
// The pointer's park for the hover arm's "off": the window's top-left corner, where no widget of the browser column sits.
constexpr long kOffX = 2;
constexpr long kOffY = 2;

constexpr int kHooks = 3;
struct Hook {
    const F::Function* row;
    const wchar_t*     prop;    // the button's delegate property
    const char*        label;
    F::Resolved        fn;
    R::FName           name;
    int32_t            off;
};
Hook g_hook[kHooks] = {{&kRowPressed, L"OnPressed", "pressed", {}, {}, -1},
                       {&kRowReleased, L"OnReleased", "released", {}, {}, -1},
                       {&kRowClicked, L"OnClicked", "clicked", {}, {}, -1}};

struct Reading {
    bool        valid = false;
    int         hits[kHooks] = {0, 0, 0};
    bool        took = false;
    const char* aimed = "n/a";
};

Phase       g_phase = Phase::Idle;
int         g_step = 0;   // index into kOrder
int         g_arm = 0;    // kOrder[g_step], the arm running
int         g_clicks = 0;
int         g_waited = 0;
void*       g_widget = nullptr;
void*       g_panel = nullptr;
int         g_hits[kHooks] = {0, 0, 0};
int         g_foreign = 0;
PC::Aim     g_aim;
const char* g_aimed = "n/a";
Reading     g_read[kArmCount];
bool        g_wasOpen = false;       // the browser was open at some arm's build, so a later close is not the first open
bool        g_reopenAsked = false;   // the reopen of the current close was issued

// What a box arm's two interceptors read from the delegates' parameter buffers. method is the commit byte of the last
// commit, -1 before one.
struct EventRead {
    bool         valid = false;
    int          changed = 0;
    int          committed = 0;
    int          nullparams = 0;
    int          method = -1;
    std::string  methods;   // every commit's method byte, in order (Enter may commit twice: the key, then the focus)
    std::wstring lastChanged;
    std::wstring committedText;
};
EventRead g_ev;        // the arm running
EventRead g_evTyped;   // the box_events arm's reading, kept for the line the box_escape arm prints
int32_t   g_boxOff[2] = {-1, -1};   // EditableTextBox: OnTextChanged, OnTextCommitted

// The hover arm's reading: what widget_click's handlers counted for the button's two delegates.
int g_hover[2] = {0, 0};   // OnHovered, OnUnhovered
void OnHovered(void* /*widget*/, void* /*params*/) { ++g_hover[0]; }
void OnUnhovered(void* /*widget*/, void* /*params*/) { ++g_hover[1]; }

Arm  CurArm() { return static_cast<Arm>(g_arm); }
bool ButtonArm() { return CurArm() == Arm::Bound || CurArm() == Arm::Unbound; }
bool HoverArm() { return CurArm() == Arm::Hover; }
bool ButtonWidget() { return ButtonArm() || HoverArm(); }   // the arms whose widget is a labelled button
bool EventArm() { return CurArm() == Arm::BoxEvents || CurArm() == Arm::BoxEscape; }
const wchar_t* TypedText() { return CurArm() == Arm::BoxEscape ? kTypedEscape : kTyped; }

bool Armed() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::native_click_probe);
    return s;
}

// Pre-dispatch on hook I's function: a call on our widget is counted and swallowed, any other caller passes. One
// instantiation per hook, since an interceptor carries no context.
// The box arms read the delegate's own parameter buffer (the FText first, then the commit method byte); a null buffer
// is counted and never dereferenced.
void ReadEventParams(int i, void* params) {
    if (!params) { ++g_ev.nullparams; return; }
    if (i == 0) {
        g_ev.lastChanged = FT::FTextToString(params);
        return;
    }
    g_ev.committedText = FT::FTextToString(params);
    g_ev.method = static_cast<const unsigned char*>(params)[FT::kFTextSize];
    if (g_ev.methods.size() < 16) g_ev.methods += static_cast<char>('0' + (g_ev.method & 7));
}

template <int I>
bool OnHook(void* self, void* params) {
    if (self != g_widget || !g_widget) { ++g_foreign; return false; }
    ++g_hits[I];
    if (EventArm() && I != 1) ReadEventParams(I, params);
    return true;
}
const GT::UFunctionInterceptor kCb[kHooks] = {&OnHook<0>, &OnHook<1>, &OnHook<2>};

// A no-argument bool UFunction of `obj`'s class or an ancestor, as text; advisory only.
const char* ReadFlag(void* obj, const wchar_t* fn) {
    void* declaring = nullptr;
    void* f = R::FindDispatchFunction(R::ClassOf(obj), fn, &declaring);
    if (!f) return "UNREADABLE";
    ue_wrap::ParamFrame frame(f);
    if (!ue_wrap::Call(obj, frame)) return "UNREADABLE";
    return frame.Get<bool>(L"ReturnValue") ? "1" : "0";
}

// The field's own Text property, the artifact the box arm reads.
std::wstring ReadFieldText(void* box) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(box), L"Text");
    if (off < 0) return L"<no Text property>";
    return FT::FTextToString(reinterpret_cast<const unsigned char*>(box) + off);
}

bool SetHint(void* box, const wchar_t* value) {
    void* f = R::FindDispatchFunction(R::ClassOf(box), L"SetHintText", nullptr);
    unsigned char text[FT::kFTextSize]{};
    if (!f || !FT::MintFText(value, text)) return false;
    ue_wrap::ParamFrame frame(f);
    if (!frame.SetRaw(L"InText", text, static_cast<int32_t>(sizeof(text)))) return false;
    return ue_wrap::Call(box, frame);
}

// The reflection facts a text-box build needs, once per process: which properties and functions resolve on
// EditableTextBox, and where.
void LogBoxReflection() {
    static bool done = false;
    if (done) return;
    done = true;
    void* cls = R::FindClass(L"EditableTextBox");
    if (!cls) return;
    const wchar_t* const props[] = {L"OnTextChanged", L"OnTextCommitted", L"RevertTextOnEscape",
                                    L"ClearKeyboardFocusOnCommit", L"SelectAllTextWhenFocused", L"IsPassword",
                                    L"WidgetStyle"};
    const wchar_t* const fns[] = {L"SetIsPassword", L"SetIsReadOnly", L"GetText"};
    std::string out;
    char item[96];
    for (const wchar_t* p : props) {
        std::snprintf(item, sizeof(item), " %ls@%d", p, R::FindPropertyOffset(cls, p));
        out += item;
    }
    for (const wchar_t* f : fns) {
        std::snprintf(item, sizeof(item), " %ls()=%s", f, R::FindDispatchFunction(cls, f, nullptr) ? "yes" : "NO");
        out += item;
    }
    UE_LOGW("[native_click_probe] EditableTextBox reflection (offset -1 = absent):%s", out.c_str());
}

void Unhook() {
    for (int i = 0; i < kHooks; ++i)
        if (g_hook[i].fn) GT::UnregisterInterceptor(g_hook[i].fn.Fn(), kCb[i]);
}

// The delegate written back first, so no engine array points into the buffer we own when the widget goes.
void Cleanup() {
    BD::Restore();
    Unhook();
    AIM::End();
    WC::Unbind(g_widget);
    if (g_widget && g_panel) U::RemoveChild(g_panel, g_widget);
    g_widget = nullptr;
    g_panel = nullptr;
}

void Finish() {
    bool complete = true;
    for (const Reading& r : g_read) complete = complete && r.valid;
    // A button that was never bound and still counts calls is an instrument that leaks, whatever the bound arm read.
    const bool unboundSilent = g_read[1].valid && g_read[1].hits[0] == 0 && g_read[1].hits[1] == 0 &&
                               g_read[1].hits[2] == 0;
    char bound[48] = "INVALID", unbound[48] = "INVALID";
    const auto counts = [](char* out, size_t n, const Reading& r) {
        std::snprintf(out, n, "%d/%d/%d of %d", r.hits[0], r.hits[1], r.hits[2], kClicks);
    };
    if (g_read[0].valid) counts(bound, sizeof(bound), g_read[0]);
    if (g_read[1].valid) counts(unbound, sizeof(unbound), g_read[1]);
    char hover[48] = "INVALID";
    if (g_read[5].valid) std::snprintf(hover, sizeof(hover), "%d/%d of %d", g_read[5].hits[0], g_read[5].hits[1], kClicks);
    char aim[96];
    AIM::Summary(aim, sizeof(aim));
    char line[512];
    std::snprintf(line, sizeof(line),
                  "bound(pressed/released/clicked)=%s unbound=%s box_click=%s box_events=%s "
                  "hover(hovered/unhovered)=%s drill_cursor=%s%s aim(%s)", bound,
                  unbound, !g_read[2].valid ? "INVALID" : g_read[2].took ? "TOOK" : "EMPTY",
                  (g_read[3].valid && g_read[4].valid) ? "READ" : "INVALID", hover,
                  coop::dev::drill_cursor::Installed() ? "installed" : "off",
                  (complete && !unboundSilent) ? " (unbound not 0/0/0)" : "", aim);
    UE_LOGW("rig: VERDICT native_click_probe %s -- %s", (complete && unboundSilent) ? "PASS" : "INVALID", line);
    g_phase = Phase::Done;
}

// The arm is over, however it ended: the drill pointer goes back to the OS, so the drill cursor stops answering a stale
// point; the next arm's aim holds it again.
void Advance() {
    ui::native_pointer::Release();
    ++g_step;
    if (g_step >= kStepCount) { Finish(); return; }
    g_arm = kOrder[g_step];
    g_phase = Phase::Build;
}

void NextArm() {
    Cleanup();
    Advance();
}

void LogInvalid(const char* why) {
    UE_LOGE("[native_click_probe] ARM %s: INVALID -- %s | aimed=%s", kArmName[g_arm], why, g_aimed);
    if (!g_read[g_arm].valid) g_read[g_arm].aimed = g_aimed;   // a valid reading from the other pass stands
}

// An arm that could not run says so; INVALID is the instrument's, not the widget's.
void ArmInvalid(const char* why) {
    LogInvalid(why);
    NextArm();
}

// The panel the arm's widget sits in is gone or replaced: the widget and the delegates' arrays belong to a screen that
// has been rebuilt, so nothing is written to them; only what we own is let go.
void ArmAbandoned(const char* why) {
    LogInvalid(why);
    BD::Forget();
    Unhook();
    AIM::Forget();
    WC::Unbind(g_widget);
    g_widget = nullptr;
    g_panel = nullptr;
    Advance();
}

void ReadArm() {
    Reading& r = g_read[g_arm];
    r.valid = true;
    r.aimed = g_aimed;
    if (HoverArm()) {
        r.hits[0] = g_hover[0];
        r.hits[1] = g_hover[1];
        UE_LOGW("[native_click_probe] ARM hover: hovered=%d unhovered=%d of %d cycles IsHovered=%s | aimed=%s",
                g_hover[0], g_hover[1], kClicks, ReadFlag(g_widget, L"IsHovered"), g_aimed);
    } else if (ButtonArm()) {
        for (int i = 0; i < kHooks; ++i) r.hits[i] = g_hits[i];
        UE_LOGW("[native_click_probe] ARM %s: pressed=%d/%d released=%d/%d clicked=%d/%d foreign=%d IsPressed=%s "
                "IsHovered=%s | aimed=%s",
                kArmName[g_arm], g_hits[0], kClicks, g_hits[1], kClicks, g_hits[2], kClicks, g_foreign,
                ReadFlag(g_widget, L"IsPressed"), ReadFlag(g_widget, L"IsHovered"), g_aimed);
    } else if (EventArm()) {
        g_ev.changed = g_hits[0];
        g_ev.committed = g_hits[2];
        g_ev.valid = true;
        if (CurArm() == Arm::BoxEvents) {
            g_evTyped = g_ev;
        } else if (g_evTyped.valid) {
            const EventRead& t = g_evTyped;
            UE_LOGW("[native_click_probe] ARM box_events: changed=%d lastChanged='%ls' committed=%d methods=%s "
                    "committedText='%ls' nullparams=%d | escape: committed=%d methods=%s textAfter='%ls' | aimed=%s",
                    t.changed, t.lastChanged.c_str(), t.committed, t.methods.c_str(), t.committedText.c_str(),
                    t.nullparams + g_ev.nullparams, g_ev.committed, g_ev.methods.c_str(), ReadFieldText(g_widget).c_str(),
                    g_aimed);
        } else {
            UE_LOGE("[native_click_probe] ARM box_events: INVALID -- the typing arm of this pass did not read");
        }
    } else {
        const std::wstring got = ReadFieldText(g_widget);
        r.took = got.find(kTyped) != std::wstring::npos;
        UE_LOGW("[native_click_probe] ARM %s: %s (%zu chars) | aimed=%s", kArmName[g_arm],
                r.took ? "TOOK" : "EMPTY", got.size(), g_aimed);
    }
    NextArm();
}

// The arm's widget, spawned and attached. False, with `why`, when a step refused.
bool BuildWidget(void* panel, const char** why) {
    if (ButtonWidget()) {
        void* btnCls = R::FindClass(L"Button");
        void* txtCls = R::FindClass(L"TextBlock");
        g_widget = btnCls ? OS::SpawnObject(btnCls, panel) : nullptr;
        void* txt = txtCls ? OS::SpawnObject(txtCls, panel) : nullptr;
        if (!g_widget || !txt) { *why = "the button or its text block would not spawn"; return false; }
        // The text block gives the button a size; a button with no child lays out to nothing.
        if (!E::SetWidgetText(txt, L"click") || !U::SetContent(g_widget, txt)) {
            *why = "the button's label would not be set";
            return false;
        }
    } else {
        void* cls = R::FindClass(L"EditableTextBox");
        g_widget = cls ? OS::SpawnObject(cls, panel) : nullptr;
        if (!g_widget) { *why = "the text box would not spawn"; return false; }
        SetHint(g_widget, L"Enter an address [IP:Port]");
    }
    if (!U::AddChild(panel, g_widget)) { *why = "the widget would not attach to the panel"; return false; }
    g_panel = panel;
    E::SetWidgetVisibility(g_widget, 0);   // ESlateVisibility::Visible -- hit-testable
    return true;
}

}  // namespace

void Tick(void* panel) {
    if (!Armed() || g_phase == Phase::Done) return;

    if (g_widget && g_panel && panel != g_panel) {
        ArmAbandoned(panel ? "the screen was rebuilt" : "the screen was closed");
        return;
    }

    switch (g_phase) {
        case Phase::Idle: {
            if (!panel) return;   // screen not built yet -- wait, do not fail
            if (coop::config::ResolveInt(::coop::config_registry::rows::pause_menu_probe) != 0) {
                // Both write the one saved-delegate list of bound_delegate.
                UE_LOGE("[native_click_probe] INVALID -- pause_menu_probe is on and shares the bound-delegate state");
                UE_LOGW("rig: VERDICT native_click_probe INVALID -- pause_menu_probe is on in the same process");
                g_phase = Phase::Done;
                return;
            }
            void* btnCls = R::FindClass(L"Button");
            bool hooksOk = btnCls != nullptr;
            for (Hook& h : g_hook) {
                h.off = btnCls ? R::FindPropertyOffset(btnCls, h.prop) : -1;
                h.fn = F::Resolve(*h.row);
                h.name = ue_wrap::fname_utils::StringToFName(h.row->Name());
                if (h.off < 0 || !h.fn || h.name.ComparisonIndex == 0) {
                    UE_LOGE("[native_click_probe] hook %s did not resolve (delegate@%d function=%d name=%d)", h.label,
                            h.off, h.fn ? 1 : 0, h.name.ComparisonIndex != 0 ? 1 : 0);
                    hooksOk = false;
                }
            }
            void* boxCls = R::FindClass(L"EditableTextBox");
            g_boxOff[0] = boxCls ? R::FindPropertyOffset(boxCls, L"OnTextChanged") : -1;
            g_boxOff[1] = boxCls ? R::FindPropertyOffset(boxCls, L"OnTextCommitted") : -1;
            if (!boxCls || !R::FindClass(L"TextBlock") || !hooksOk) {
                UE_LOGE("[native_click_probe] INVALID -- a class, a delegate offset, a target or its name did not "
                        "resolve");
                UE_LOGW("rig: VERDICT native_click_probe INVALID -- a class, a delegate offset or a target did not "
                        "resolve");
                g_phase = Phase::Done;
                return;
            }
            g_phase = Phase::Build;
            return;
        }

        case Phase::Build: {
            if (!panel) return;
            // The box_escape arm's Escape closes the browser, as it does for a player, and a widget on a hidden screen
            // never lays out: every arm after it would end at the aim. The screen is opened again the way the MULTIPLAYER
            // button opens it, once per close, and the arm waits for it.
            if (ui::server_browser_surface::IsOpen()) {
                g_wasOpen = true;
                g_reopenAsked = false;
            } else if (g_wasOpen) {
                if (!g_reopenAsked) {
                    g_reopenAsked = true;
                    ui::server_browser_surface::Open();
                }
                return;
            }
            for (int& n : g_hits) n = 0;
            for (int& n : g_hover) n = 0;
            g_foreign = g_clicks = g_waited = 0;
            g_aimed = "n/a";
            g_ev = EventRead{};
            PC::Forget(g_aim);
            const char* why = "";
            if (CurArm() == Arm::Aim) {
                // The arm builds, moves and clicks its own button: its state machine is in native_click_probe_aim.
                if (!AIM::Begin(panel, &why)) { ArmInvalid(why); return; }
                g_phase = Phase::AimArm;
                return;
            }
            if (!BuildWidget(panel, &why)) { ArmInvalid(why); return; }
            if (EventArm()) {
                LogBoxReflection();
                // Entry 0 is the changed delegate's target (hook 0), entry 1 the commit's (hook 2).
                const int hookOf[2] = {0, 2};
                for (int h : hookOf)
                    if (!GT::RegisterInterceptor(g_hook[h].fn, kCb[h])) {
                        ArmInvalid("an interceptor was not taken");
                        return;
                    }
                BD::Reserve(2);
                for (int i = 0; i < 2; ++i)
                    if (g_boxOff[i] < 0 ||
                        !BD::BindOne(g_widget, g_boxOff[i], BD::EntryFor(g_widget, g_hook[hookOf[i]].name))) {
                        ArmInvalid("a text box delegate did not resolve or had no room and no buffer");
                        return;
                    }
            }
            if (HoverArm() && (!WC::BindDelegate(g_widget, L"OnHovered", &OnHovered) ||
                               !WC::BindDelegate(g_widget, L"OnUnhovered", &OnUnhovered))) {
                ArmInvalid("a hover delegate was not bound by widget_click");
                return;
            }
            if (ButtonArm()) {
                for (int i = 0; i < kHooks; ++i)
                    if (!GT::RegisterInterceptor(g_hook[i].fn, kCb[i])) {
                        ArmInvalid("an interceptor was not taken");
                        return;
                    }
                if (CurArm() == Arm::Bound) {
                    BD::Reserve(kHooks);
                    for (const Hook& h : g_hook)
                        if (!BD::BindOne(g_widget, h.off, BD::EntryFor(g_widget, h.name))) {
                            ArmInvalid("a delegate had no room and no buffer");
                            return;
                        }
                }
            }
            g_phase = Phase::Aim;
            return;
        }

        case Phase::Aim:
            switch (PC::AimAtWidget(g_aim, g_widget)) {
                case PC::Aimed::NoWindow:
                    g_aimed = "NoWindow";
                    ArmInvalid("the game window was not found to post to");
                    return;
                case PC::Aimed::Covered:
                    g_aimed = "Covered";
                    ArmInvalid(PC::kCoveredText);
                    return;
                case PC::Aimed::Wait:
                    if (++g_waited >= kBound) {
                        g_aimed = "Wait-bound";
                        ArmInvalid("the pointer never reached the widget");
                    }
                    return;
                case PC::Aimed::On:
                    g_aimed = "On";
                    g_waited = 0;
                    g_phase = HoverArm() ? Phase::HoverOn : Phase::Down;
                    return;
            }
            return;

        case Phase::Down:
            switch (PC::PostDown(g_aim, g_widget)) {
                case PC::Pressed::Sent:     break;
                case PC::Pressed::Moved:    g_phase = Phase::Aim; return;
                case PC::Pressed::NoWindow:
                    g_aimed = "NoWindow";
                    ArmInvalid("the game window was not found to post to");
                    return;
            }
            g_waited = 0;
            // The release is posted on the next tick: the press is the drill's own state, and the messages reach the
            // window in order.
            g_phase = Phase::Up;
            return;

        case Phase::Up:
            if (!PC::PostUp(g_aim)) { g_aimed = "NoWindow"; ArmInvalid("the game window was not found to post to"); return; }
            g_waited = 0;
            g_phase = Phase::Settle;
            return;

        case Phase::Settle:
            if (++g_waited < kSettleTicks) return;
            g_waited = 0;
            if (!ButtonArm()) {
                // No focus call: whether the click alone focused the box is the question.
                for (const wchar_t* p = TypedText(); *p; ++p)
                    if (!coop::dev::game_window::PostChar(*p)) {
                        g_aimed = "NoWindow";
                        ArmInvalid("the game window was not found to post the characters to");
                        return;
                    }
                g_phase = Phase::Typed;
                return;
            }
            if (++g_clicks < kClicks) { g_phase = Phase::Aim; return; }
            ReadArm();
            return;

        case Phase::Typed:
            if (++g_waited < kSettleTicks) return;
            if (!EventArm()) { ReadArm(); return; }
            {
                // The key the way game_window posts it: WM_KEYDOWN then WM_KEYUP, and no WM_CHAR (the keyboard's own
                // Enter would also give a carriage-return character through TranslateMessage).
                const unsigned vk = CurArm() == Arm::BoxEscape ? VK_ESCAPE : VK_RETURN;
                if (!coop::dev::game_window::PostKeyPress(vk)) {
                    g_aimed = "NoWindow";
                    ArmInvalid("the game window was not found to post the key to");
                    return;
                }
                UE_LOGW("[native_click_probe] ARM %s: posted vk=0x%02X as WM_KEYDOWN + WM_KEYUP, no WM_CHAR",
                        kArmName[g_arm], vk);
            }
            g_waited = 0;
            g_phase = Phase::Keyed;
            return;

        case Phase::Keyed:
            if (++g_waited < kSettleTicks) return;
            ReadArm();
            return;

        case Phase::HoverOn:
            // Slate raises the hover on its own tick after the move: the pointer rests on the button for a settle.
            if (++g_waited < kSettleTicks) return;
            g_waited = 0;
            if (!PC::Move(g_aim, kOffX, kOffY)) { g_aimed = "NoWindow"; ArmInvalid("the game window was not found to post to"); return; }
            g_phase = Phase::HoverOff;
            return;

        case Phase::HoverOff:
            if (++g_waited < kSettleTicks) return;
            g_waited = 0;
            if (++g_clicks < kClicks) { g_phase = Phase::Aim; return; }
            ReadArm();
            return;

        case Phase::AimArm:
            switch (AIM::Tick(panel)) {
                case AIM::Result::Running:
                    return;
                case AIM::Result::Done:
                    g_read[g_arm].valid = true;
                    g_read[g_arm].aimed = "On";
                    NextArm();
                    return;
                case AIM::Result::Abandoned:
                    ArmAbandoned(panel ? "the screen was rebuilt mid-measure" : "the screen was closed mid-measure");
                    return;
                case AIM::Result::Invalid:
                    ArmInvalid(AIM::Why());
                    return;
            }
            return;

        case Phase::Done:
            return;
    }
}

}  // namespace coop::dev::native_click_probe

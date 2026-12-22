// coop/dev/hs_drill_window.cpp -- the key steps of the host walk's session window (see coop/dev/hs_drill.h and hs_drill_detail.h): what
// a posted Enter and Escape do in the window's name box and with no box focused, and that a closing window gives the keyboard back
// to the game's menu.
//
// The instrument is a count of the game's own ui_menu_C::OnKeyDown calls with the key Escape (a post observer, registered only
// when the walk is on). The main menu's save page answers Escape with nothing, so what the count proves is whether the menu HEARS
// the key, not what it does with it: the closing Escape must leave it unchanged (the window took the key); with the give-back
// skipped once (ui/native_surface's drill seam) a posted Escape must not reach the menu; with the give-back made, one posted Escape
// must reach it exactly once.
//
// Every FAIL is read at its event: the key's hand-over to the game thread (ui/native_keys' count of Escape and Enter presses the
// window procedure has seen) and the game-thread drains after it, where the window's handler and the game's have run. A wait past
// its bound ends INVALID, never FAIL.

#include "hs_drill_detail.h"

#include "coop/dev/game_window.h"
#include "coop/dev/posted_click.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/hs_drill.h"
#include "coop/dev/native_dialog_drill.h"
#include "coop/session/host_intent.h"
#include "ui/host_session_settings.h"
#include "ui/native_keys.h"
#include "ui/native_surface.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/widget_focus.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::hs_drill {

bool WindowKeysOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::hs_drill_window_red);
    return s;
}

namespace detail {
namespace {

namespace PC  = coop::dev::posted_click;
namespace GW  = coop::dev::game_window;
namespace HSS = ui::host_session_settings;
namespace NK  = ui::native_keys;
namespace GT  = ue_wrap::game_thread;
namespace R   = ue_wrap::reflection;
namespace ND  = coop::dev::native_dialog_drill;

UE_FACT_FN(kRowMenuKey, "dev.hs_drill", L"ui_menu_C", L"OnKeyDown", Declared);

constexpr int      kBoundTicks = 600;       // a wait on the window procedure or on a widget, in ticks; past it the drill is INVALID
constexpr uint64_t kSettlePasses = 30;      // the window's layout is given this many game-thread drains after it opens again
constexpr int      kQuietPasses = 2;        // the drains after a key's hand-over that a "does not reach the menu" read waits out
constexpr wchar_t  kTyped[] = L"hostwin";   // typed after the click in the name box

// The legs, in order. A box leg clicks the name box, and Enter (or Escape) is posted to it. Close1 is the closing Escape with the
// menu's keyboard give-back skipped once, Control a posted Escape the menu must not hear then; the walk presses the bar again
// (Reopen1), Escape leaves the box again, Close2 is the closing Escape with the give-back made, and Heard one more Escape that
// the menu must hear exactly once. The walk presses the bar a last time (Reopen2) and goes on to the Host press.
enum class Phase { EnterInBox, EscapeInBox, Close1, Control, Reopen1, EscapeInBox2, Close2, Heard, Reopen2, Done };
enum class Sub { Aim, Down, Up, WaitFocus, WaitText, PostKey, WaitKey };

struct State {
    Phase    phase = Phase::EnterInBox;
    Sub      sub = Sub::Aim;
    PC::Aim  aim;
    int      ticks = 0;
    bool     started = false;
    int      surfacesBefore = 0;   // modal surfaces held by owners other than the window, when it first stood
    std::string firstName;     // what the name box read when the window first opened: the answers the window opens with
    std::string before;        // the box's text just before the key was posted
    unsigned armedBefore = 0;  // the intent's armed tally when the first leg began
    uint32_t keysBefore = 0;   // ui/native_keys' count of Escape and Enter presses when the key was posted
    bool     keySeen = false;  // the window procedure has handed the posted key over
    uint64_t seenSerial = 0;   // the game thread's drain count at that moment
    uint32_t escBefore = 0;    // the menu's Escape count when the key was posted
    uint32_t unreadBefore = 0; // the menu's unreadable-key count at that moment
    uint64_t settleFrom = 0;   // the drain count when the window was seen open again, 0 before
} g;

// The game's menu's OnKeyDown calls, counted by the post observer: Escape, and those whose key could not be read. The menu runs
// on the game thread.
std::atomic<uint32_t> g_menuEscapes{0};
std::atomic<uint32_t> g_menuKeysUnread{0};
std::atomic<bool>     g_keyWatchLive{false};
ue_wrap::class_ready::Group* g_keyGroup = nullptr;

// Whether the OnKeyDown frame's key is Escape, read the way the game reads it: UKismetInputLibrary::GetKey on a copy of the frame's
// FKeyEvent. `read` is false when any step is missing.
bool IsEscape(void* function, void* params, bool& read) {
    read = false;
    const int32_t at = R::FindParamOffset(function, L"InKeyEvent");
    const int32_t size = R::FindParamSize(function, L"InKeyEvent");
    void* const cls = R::FindClass(L"KismetInputLibrary");
    void* const fn = cls ? R::FindFunction(cls, L"GetKey") : nullptr;
    void* const cdo = cls ? R::FindClassDefaultObject(L"KismetInputLibrary") : nullptr;
    if (!params || at < 0 || size <= 0 || !fn || !cdo || R::FindParamSize(fn, L"Input") != size) return false;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid() || !f.SetRaw(L"Input", static_cast<const uint8_t*>(params) + at, size) || !ue_wrap::Call(cdo, f)) return false;
    R::FName name{};
    if (!f.GetRaw(L"ReturnValue", &name, sizeof(name))) return false;
    read = true;
    return R::ToString(name) == L"Escape";
}

void OnMenuKeyPost(void*, void* function, void* params) {
    bool read = false;
    const bool escape = IsEscape(function, params, read);
    if (!read) g_menuKeysUnread.fetch_add(1, std::memory_order_relaxed);
    else if (escape) g_menuEscapes.fetch_add(1, std::memory_order_relaxed);
}

bool OnMenuClassReady(void*, void* const* classes) {
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::ResolveOn(kRowMenuKey, classes[0]);
    if (!fn) {
        UE_LOGE("hs_drill: ui_menu_C is loaded and has no OnKeyDown to observe");
        return false;
    }
    const bool ok = GT::RegisterPostObserver(fn, &OnMenuKeyPost);
    g_keyWatchLive.store(ok, std::memory_order_relaxed);
    UE_LOGI("hs_drill: post-observer on ui_menu_C::OnKeyDown %s", ok ? "registered" : "REFUSED (observer table full)");
    return ok;
}
void OnMenuClassGone(void*) { g_keyWatchLive.store(false, std::memory_order_relaxed); }

WindowVerdict Say(WindowEnd end, const char* fmt, ...) {
    char reason[300];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(reason, sizeof(reason), fmt, args);
    va_end(args);
    WindowVerdict v;
    v.end = end;
    v.reason = reason;
    return v;
}

WindowVerdict NoWindow() { return Say(WindowEnd::Invalid, "the game window was not found to post to"); }

const char* KeyName(Phase p) { return p == Phase::EnterInBox ? "Enter" : "Escape"; }

void Next(Phase p, Sub s) {
    g.phase = p;
    g.sub = s;
    g.ticks = 0;
    g.keySeen = false;
    g.settleFrom = 0;
    PC::Forget(g.aim);
}

// The click on the name box, the way a hand does it: aim, press, release. Done when the box holds the keyboard.
WindowVerdict ClickBox(const char* leg, bool& focused) {
    focused = false;
    void* const box = HSS::NameBox();
    if (!box) return Say(WindowEnd::Invalid, "%s: the window's name box is gone", leg);
    switch (g.sub) {
        case Sub::Aim:
            switch (PC::AimAtWidget(g.aim, box)) {
                case PC::Aimed::NoWindow: return NoWindow();
                case PC::Aimed::Covered:  return Say(WindowEnd::Invalid, "%s: the name box: %s", leg, PC::kCoveredText);
                case PC::Aimed::Wait:
                    if (++g.ticks >= kBoundTicks) return Say(WindowEnd::Invalid, "%s: the pointer never reached the name box", leg);
                    return {};
                case PC::Aimed::On: g.sub = Sub::Down; g.ticks = 0; return {};
            }
            return {};
        case Sub::Down:
            switch (PC::PostDown(g.aim, box)) {
                case PC::Pressed::Sent:     g.sub = Sub::Up; g.ticks = 0; return {};
                case PC::Pressed::Moved:    g.sub = Sub::Aim; return {};
                case PC::Pressed::NoWindow: return NoWindow();
            }
            return {};
        case Sub::Up:
            switch (PC::AwaitPress(g.aim, box, "the name box")) {
                case PC::Landing::Wait:   return {};
                case PC::Landing::Lost:   g.sub = Sub::Aim; return {};
                case PC::Landing::GaveUp: return Say(WindowEnd::Invalid, "%s: %s", leg, PC::kNeverPressedText);
                case PC::Landing::Landed: break;
            }
            if (!PC::PostUp(g.aim)) return NoWindow();
            g.sub = Sub::WaitFocus;
            g.ticks = 0;
            return {};
        case Sub::WaitFocus:
            if (HSS::NameFocused()) { focused = true; return {}; }
            if (++g.ticks >= kBoundTicks) return Say(WindowEnd::Invalid, "%s: a click on the name box never gave it the keyboard", leg);
            return {};
        default: return {};
    }
}

// The key is posted; this is asked every tick until the window procedure has handed it over and `passes` game-thread drains have
// begun since, so the window's handler and the game's have run. True when so.
bool KeyHandled(int passes = 1) {
    if (!g.keySeen) {
        if (NK::ModalKeysSeen() != g.keysBefore) {
            g.keySeen = true;
            g.seenSerial = GT::DrainSerial();
        }
        return false;
    }
    return GT::DrainSerial() >= g.seenSerial + static_cast<uint64_t>(passes);
}

// A key the way a hand makes it: the key-down, the character the window's queue makes of it (Enter and Escape make one; a box
// must ignore it), the key-up. `withChar` is for the legs that put the key to a text box.
bool PostKey(unsigned vk, bool withChar) {
    g.keysBefore = NK::ModalKeysSeen();
    g.keySeen = false;
    g.escBefore = g_menuEscapes.load(std::memory_order_relaxed);
    g.unreadBefore = g_menuKeysUnread.load(std::memory_order_relaxed);
    if (!GW::PostKeyDown(vk)) return false;
    if (withChar && !GW::PostChar(vk == VK_RETURN ? L'\r' : L'\x1b')) return false;
    return GW::PostKeyUp(vk);
}

// What a key in the name box must leave: the window open, nothing hosted, the box off the keyboard, its text as it was.
WindowVerdict JudgeBoxKey(const char* key) {
    if (!HSS::IsOpen()) return Say(WindowEnd::Fail, "%s in the name box closed the window", key);
    if (coop::host_intent::Tallies().armed != g.armedBefore)
        return Say(WindowEnd::Fail, "%s in the name box armed a host intent: the window hosted", key);
    if (HSS::NameFocused()) return Say(WindowEnd::Fail, "%s was handled and the name box still holds the keyboard", key);
    if (HSS::NameText() != g.before)
        return Say(WindowEnd::Fail, "%s changed the name box's text to '%s', it read '%s'", key, HSS::NameText().c_str(), g.before.c_str());
    return {};
}

WindowVerdict BoxLeg() {
    const char* const key = KeyName(g.phase);
    if (g.sub != Sub::WaitText && g.sub != Sub::PostKey && g.sub != Sub::WaitKey) {
        bool focused = false;
        const WindowVerdict v = ClickBox(key, focused);
        if (v.end != WindowEnd::Going) return v;
        if (!focused) return {};
        g.sub = g.phase == Phase::EnterInBox ? Sub::WaitText : Sub::PostKey;
        g.ticks = 0;
        if (g.phase == Phase::EnterInBox) {
            for (const wchar_t* p = kTyped; *p; ++p)
                if (!GW::PostChar(*p)) return NoWindow();
        }
        return {};
    }
    switch (g.sub) {
        case Sub::WaitText:
            // The typed characters are the box's own business (the engine edits it); the box reads them or the leg is no test.
            if (HSS::NameText().find("hostwin") == std::string::npos) {
                if (++g.ticks >= kBoundTicks) return Say(WindowEnd::Invalid, "the characters typed in the name box never landed");
                return {};
            }
            g.sub = Sub::PostKey;
            return {};
        case Sub::PostKey:
            g.before = HSS::NameText();
            if (!PostKey(g.phase == Phase::EnterInBox ? VK_RETURN : VK_ESCAPE, true)) return NoWindow();
            UE_LOGI("hs_drill: window: %s posted in the name box, which reads '%s'", key, g.before.c_str());
            g.sub = Sub::WaitKey;
            g.ticks = 0;
            return {};
        case Sub::WaitKey: {
            if (!KeyHandled()) {
                if (++g.ticks >= kBoundTicks * 2) return Say(WindowEnd::Invalid, "the posted %s was never handed over", key);
                return {};
            }
            const WindowVerdict v = JudgeBoxKey(key);
            if (v.end != WindowEnd::Going) return v;
            UE_LOGI("hs_drill: window: %s left the name box, kept its text, kept the window and hosted nothing", key);
            Next(g.phase == Phase::EnterInBox ? Phase::EscapeInBox : g.phase == Phase::EscapeInBox ? Phase::Close1 : Phase::Close2,
                 g.phase == Phase::EnterInBox ? Sub::Aim : Sub::PostKey);
            return {};
        }
        default: return {};
    }
}

// The menu's Escapes since the key was posted, or a verdict when a key of the menu could not be read meanwhile.
WindowVerdict MenuKeysRead(uint32_t& escapes) {
    escapes = g_menuEscapes.load(std::memory_order_relaxed) - g.escBefore;
    if (g_menuKeysUnread.load(std::memory_order_relaxed) != g.unreadBefore)
        return Say(WindowEnd::Invalid, "the key of a ui_menu_C::OnKeyDown call could not be read: the Escape count measures nothing");
    return {};
}

// Whether the menu holds the keyboard, or a verdict when that could not be read.
WindowVerdict MenuHolds(void* menu, const char* when, bool& holds) {
    holds = false;
    if (!ue_wrap::umg::HoldsUserFocus(menu, holds))
        return Say(WindowEnd::Invalid, "the menu's keyboard focus could not be read %s", when);
    return {};
}

// The closing Escape, no box focused. `skipped`: the menu's keyboard give-back is skipped once (the control), so the menu must
// not hold the keyboard afterwards; otherwise it must.
WindowVerdict CloseLeg(void* menu, bool skipped) {
    if (g.sub == Sub::PostKey) {
        if (HSS::NameFocused()) return Say(WindowEnd::Invalid, "a box still holds the keyboard before the closing Escape");
        // The checks after the close prove the give-back only if the menu does not already hold the keyboard here.
        bool before = false;
        if (const WindowVerdict v = MenuHolds(menu, "before the closing Escape", before); v.end != WindowEnd::Going) return v;
        if (before) return Say(WindowEnd::Invalid, "the menu never lost the keyboard while the window was up");
        if (skipped) ND::ArmGiveBackSkip(true);
        if (!PostKey(VK_ESCAPE, false)) return NoWindow();
        g.sub = Sub::WaitKey;
        g.ticks = 0;
        return {};
    }
    if (!KeyHandled(kQuietPasses)) {
        if (++g.ticks >= kBoundTicks * 2) return Say(WindowEnd::Invalid, "the posted Escape was never handed over");
        return {};
    }
    if (HSS::IsOpen()) return Say(WindowEnd::Fail, "Escape with no box focused did not close the window");
    uint32_t escapes = 0;
    if (const WindowVerdict v = MenuKeysRead(escapes); v.end != WindowEnd::Going) return v;
    if (escapes != 0)
        return Say(WindowEnd::Fail, "the Escape that closed the window also reached the game's menu %u time(s): the window did not take the key", escapes);
    bool holds = false;
    if (const WindowVerdict v = MenuHolds(menu, "after the window closed", holds); v.end != WindowEnd::Going) return v;
    if (skipped) {
        if (ND::ArmGiveBackSkip(false))
            return Say(WindowEnd::Invalid, "the window remembered no menu focus, so the give-back was never asked: the control proves nothing");
        if (holds) return Say(WindowEnd::Invalid, "the menu holds the keyboard though the give-back was skipped: the control proves nothing");
        UE_LOGI("hs_drill: window: Escape with no box focused closed the window and the menu heard no key; the give-back was skipped");
        Next(Phase::Control, Sub::PostKey);
        return {};
    }
    if (!holds) return Say(WindowEnd::Fail, "the menu did not get the keyboard back when the window closed");
    UE_LOGI("hs_drill: window: Escape with no box focused closed the window and the menu heard no key; the menu holds the keyboard again");
    Next(Phase::Heard, Sub::PostKey);
    return {};
}

// The control: with the give-back skipped, a posted Escape must not reach the menu, or the count after the real give-back would
// prove nothing. Then the walk presses the bar again.
WindowVerdict ControlLeg() {
    if (g.sub == Sub::PostKey) {
        if (!PostKey(VK_ESCAPE, false)) return NoWindow();
        g.sub = Sub::WaitKey;
        g.ticks = 0;
        return {};
    }
    if (!KeyHandled(kQuietPasses)) {
        if (++g.ticks >= kBoundTicks * 2) return Say(WindowEnd::Invalid, "the control Escape was never handed over");
        return {};
    }
    uint32_t escapes = 0;
    if (const WindowVerdict v = MenuKeysRead(escapes); v.end != WindowEnd::Going) return v;
    if (escapes != 0) return Say(WindowEnd::Invalid, "the menu hears Escape without the give-back: the fix proves nothing");
    UE_LOGI("hs_drill: window: the control Escape with the give-back skipped did not reach the menu");
    Next(Phase::Reopen1, Sub::Aim);
    return Say(WindowEnd::Press, "the window is closed; the bar is pressed again");
}

// One more Escape with the give-back made: the menu must hear it exactly once. Then the walk presses the bar a last time.
WindowVerdict HeardLeg() {
    if (g.sub == Sub::PostKey) {
        if (!PostKey(VK_ESCAPE, false)) return NoWindow();
        g.sub = Sub::WaitKey;
        g.ticks = 0;
        return {};
    }
    if (!KeyHandled(kQuietPasses)) {
        if (++g.ticks >= kBoundTicks * 2) return Say(WindowEnd::Invalid, "the posted Escape was never handed over");
        return {};
    }
    uint32_t escapes = 0;
    if (const WindowVerdict v = MenuKeysRead(escapes); v.end != WindowEnd::Going) return v;
    if (escapes != 1)
        return Say(WindowEnd::Fail, "the menu did not get the keyboard back when the window closed: a posted Escape reached it %u time(s), not once", escapes);
    UE_LOGI("hs_drill: window: the menu heard the posted Escape once after the window closed");
    Next(Phase::Reopen2, Sub::Aim);
    return Say(WindowEnd::Press, "the window is closed; the bar is pressed again");
}

// The window opened again: its name reads as the first time. The first reopening goes on to the box legs, once the layout has had
// its drains; the second ends the key steps.
WindowVerdict ReopenLeg() {
    if (!HSS::IsOpen()) return {};
    if (const std::string now = HSS::NameText(); now != g.firstName)
        return Say(WindowEnd::Fail, "the window opened again with the name '%s', not the answers it first opened with ('%s')",
                   now.c_str(), g.firstName.c_str());
    if (g.phase == Phase::Reopen2) {
        UE_LOGI("hs_drill: window: opened again, the name box reads '%s' as it did the first time", g.firstName.c_str());
        g.phase = Phase::Done;
        return Say(WindowEnd::Done, "the window's key steps are done");
    }
    if (g.settleFrom == 0) g.settleFrom = GT::DrainSerial();
    if (GT::DrainSerial() < g.settleFrom + kSettlePasses) return {};
    UE_LOGI("hs_drill: window: opened again, the name box reads '%s' as it did the first time", g.firstName.c_str());
    Next(Phase::EscapeInBox2, Sub::Aim);
    return {};
}

}  // namespace

bool WindowStarted() { return g.started; }

bool WindowDone() { return g.phase == Phase::Done; }

void InstallKeyWatch() {
    static const wchar_t* const kNames[] = {L"ui_menu_C"};
    g_keyGroup = ue_wrap::class_ready::Watch(kNames, 1, &OnMenuClassReady, &OnMenuClassGone, nullptr);
    if (!g_keyGroup) UE_LOGE("hs_drill: class_ready refused the ui_menu_C watch -- the menu's Escapes are not counted");
}

WindowVerdict WindowTick(void* menu) {
    if (!g.started) {
        if (!g_keyWatchLive.load(std::memory_order_relaxed))
            return Say(WindowEnd::Invalid, "the observer on ui_menu_C::OnKeyDown is not live: the menu's Escapes cannot be counted");
        g.started = true;
        g.firstName = HSS::NameText();
        g.armedBefore = coop::host_intent::Tallies().armed;
        // The window is one of the modal surfaces held now; the others are not its to answer for.
        g.surfacesBefore = ui::native_surface::ModalCount() - (HSS::IsOpen() ? 1 : 0);
        UE_LOGI("hs_drill: window: the name box reads '%s'; the key steps begin", g.firstName.c_str());
    }
    switch (g.phase) {
        case Phase::EnterInBox:
        case Phase::EscapeInBox:
        case Phase::EscapeInBox2: return BoxLeg();
        case Phase::Close1:       return CloseLeg(menu, true);
        case Phase::Close2:       return CloseLeg(menu, false);
        case Phase::Control:      return ControlLeg();
        case Phase::Heard:        return HeardLeg();
        case Phase::Reopen1:
        case Phase::Reopen2:      return ReopenLeg();
        case Phase::Done:         return Say(WindowEnd::Done, "done");
    }
    return {};
}

bool SurfaceHeld(int& held, int& before) {
    held = ui::native_surface::ModalCount();
    before = g.surfacesBefore;
    return held > before;
}

}  // namespace detail
}  // namespace coop::dev::hs_drill

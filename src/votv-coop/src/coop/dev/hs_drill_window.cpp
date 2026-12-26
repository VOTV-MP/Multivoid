// coop/dev/hs_drill_window.cpp -- the key steps of the host walk's session window (see coop/dev/hs_drill.h and hs_drill_detail.h): what
// a posted Enter and Escape do in the window's name box and with no box focused, and that a closing window gives the keyboard back
// to the game's menu. With hs_drill_port, then, what the line under the window's answers says as they change. With hs_drill_rows
// the drop-downs' leg (hs_drill_rows.cpp) stands in place of all of these.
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
#include "coop/net/protocol.h"   // kDefaultPort
#include "coop/session/host_intent.h"
#include "coop/session/host_start.h"
#include "coop/text/utf8_codec.h"
#include "harness/screenshot.h"
#include "l10n/l10n.h"
#include "ui/host_session_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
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
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>

namespace coop::dev::hs_drill {

bool WindowKeysOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::hs_drill_window_red);
    return s;
}

bool PortRowFixed() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::hs_drill_port_red);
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

constexpr int      kShotSettleTicks = 30;   // the ticks a repaint is given before a picture of the line

// The legs, in order. A box leg clicks the name box, and Enter (or Escape) is posted to it. Close1 is the closing Escape with the
// menu's keyboard give-back skipped once, Control a posted Escape the menu must not hear then; the walk presses the bar again
// (Reopen1), Escape leaves the box again, Close2 is the closing Escape with the give-back made, and Heard one more Escape that
// the menu must hear exactly once. The walk presses the bar a last time (Reopen2), Answers runs with hs_drill_port, and it
// goes on to the Host press.
enum class Phase { EnterInBox, EscapeInBox, Close1, Control, Reopen1, EscapeInBox2, Close2, Heard, Reopen2, Answers, Done };
enum class Sub { Aim, Down, Up, WaitFocus, WaitText, PostKey, WaitKey, ReadLine, Shot };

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
    int      state = 0;        // which of the answers of kAnswers is read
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

// A posted click on `w`, the way a hand does it: aim, press, release. `released` once the release is posted.
WindowVerdict Click(const char* leg, void* w, const char* what, bool& released) {
    released = false;
    switch (g.sub) {
        case Sub::Aim:
            switch (PC::AimAtWidget(g.aim, w)) {
                case PC::Aimed::NoWindow: return NoWindow();
                case PC::Aimed::Covered:  return Say(WindowEnd::Invalid, "%s: %s: %s", leg, what, PC::kCoveredText);
                case PC::Aimed::Wait:
                    if (++g.ticks >= kBoundTicks) return Say(WindowEnd::Invalid, "%s: the pointer never reached %s", leg, what);
                    return {};
                case PC::Aimed::On: g.sub = Sub::Down; g.ticks = 0; return {};
            }
            return {};
        case Sub::Down:
            switch (PC::PostDown(g.aim, w)) {
                case PC::Pressed::Sent:     g.sub = Sub::Up; g.ticks = 0; return {};
                case PC::Pressed::Moved:    g.sub = Sub::Aim; return {};
                case PC::Pressed::NoWindow: return NoWindow();
            }
            return {};
        case Sub::Up:
            switch (PC::AwaitPress(g.aim, w, what)) {
                case PC::Landing::Wait:   return {};
                case PC::Landing::Lost:   g.sub = Sub::Aim; return {};
                case PC::Landing::GaveUp: return Say(WindowEnd::Invalid, "%s: %s", leg, PC::kNeverPressedText);
                case PC::Landing::Landed: break;
            }
            if (!PC::PostUp(g.aim)) return NoWindow();
            released = true;
            return {};
        default: return {};
    }
}

// The click on the name box. Done when the box holds the keyboard.
WindowVerdict ClickBox(const char* leg, bool& focused) {
    focused = false;
    void* const box = HSS::NameBox();
    if (!box) return Say(WindowEnd::Invalid, "%s: the window's name box is gone", leg);
    if (g.sub == Sub::WaitFocus) {
        if (HSS::NameFocused()) { focused = true; return {}; }
        if (++g.ticks >= kBoundTicks) return Say(WindowEnd::Invalid, "%s: a click on the name box never gave it the keyboard", leg);
        return {};
    }
    bool released = false;
    const WindowVerdict v = Click(leg, box, "the name box", released);
    if (released) {
        g.sub = Sub::WaitFocus;
        g.ticks = 0;
    }
    return v;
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
// its drains; the second ends the key steps, or goes on to the answers the same way.
WindowVerdict ReopenLeg() {
    if (!HSS::IsOpen()) return {};
    if (const std::string now = HSS::NameText(); now != g.firstName)
        return Say(WindowEnd::Fail, "the window opened again with the name '%s', not the answers it first opened with ('%s')",
                   now.c_str(), g.firstName.c_str());
    if (g.phase == Phase::Reopen2 && !PortRowArm()) {
        UE_LOGI("hs_drill: window: opened again, the name box reads '%s' as it did the first time", g.firstName.c_str());
        g.phase = Phase::Done;
        return Say(WindowEnd::Done, "the window's key steps are done");
    }
    if (g.settleFrom == 0) g.settleFrom = GT::DrainSerial();
    if (GT::DrainSerial() < g.settleFrom + kSettlePasses) return {};
    UE_LOGI("hs_drill: window: opened again, the name box reads '%s' as it did the first time", g.firstName.c_str());
    Next(g.phase == Phase::Reopen2 ? Phase::Answers : Phase::EscapeInBox2, g.phase == Phase::Reopen2 ? Sub::ReadLine : Sub::Aim);
    return {};
}

// The games the tick and the password box make, in the order the drill makes them: blanks typed, which ask no password, a
// password typed in their place, the tick off, the password erased. It ends on the game no list shows, which is the one the
// walk then hosts.
struct Answers {
    bool           listed;
    const wchar_t* typed;   // what the password box holds
    const wchar_t* shot;
    bool password() const { return std::wstring(typed).find_first_not_of(L' ') != std::wstring::npos; }
};
constexpr wchar_t kSecret[] = L"moss";
constexpr wchar_t kBlanks[] = L"    ";
constexpr Answers kAnswers[] = {{true, L"", L"host-window-listed.png"},
                                {true, kBlanks, L"host-window-listed-blanks.png"},
                                {true, kSecret, L"host-window-listed-password.png"},
                                {false, kSecret, L"host-window-hidden-password.png"},
                                {false, L"", L"host-window-hidden.png"}};
constexpr int     kAnswerCount = sizeof(kAnswers) / sizeof(kAnswers[0]);

// The line under the answers: who can join the game the drill's own clicks have made and, under it, how the picked connection is
// set up, which for port forwarding names the port of net.port. The words are the window's own table; that the screen follows the
// answers is what is judged.
WindowVerdict JudgeLine(const Answers& a) {
    std::wstring shown;
    if (!ui::mod_settings::calls::GetText(HSS::StatusText(), L"TextBlock", L"GetText", shown))
        return Say(WindowEnd::Invalid, "the window's line could not be read");
    const std::string line = coop::text::ToUtf8(shown);
    const std::string want = HSS::WhoCanJoinText(a.listed, a.password(), false, true) + "\n" +
                             HSS::ConnectionHint(HSS::OpenPortGame());
    const char* const made = a.password() ? (a.listed ? "a listed game with a password" : "a hidden game with a password")
                             : *a.typed   ? "a listed game with only blanks for a password"
                             : a.listed   ? "a listed game"
                                          : "a hidden game";
    if (shown != coop::text::FromUtf8Lossy(want.data(), want.size()))   // wide: ToUtf8 drops the line break
        return Say(WindowEnd::Fail, "under %s the window says '%s'", made, line.c_str());
    const std::string port = std::to_string(static_cast<unsigned>(coop::host_start::PlayerListenPort()));
    if (HSS::OpenPortGame() && line.find(port) == std::string::npos)
        return Say(WindowEnd::Fail, "under %s the line for port forwarding does not name net.port %s: '%s'", made, port.c_str(),
                   line.c_str());
    UE_LOGI("hs_drill: window: under %s it says '%s'", made, line.c_str());
    return {};
}

// The quiet line under the title: the save the run plays.
WindowVerdict JudgeSaveLine() {
    std::wstring shown;
    if (!ui::mod_settings::calls::GetText(HSS::SaveLineText(), L"TextBlock", L"GetText", shown))
        return Say(WindowEnd::Invalid, "the window's line naming the save could not be read");
    const std::string slot = coop::config::ResolveString(::coop::config_registry::rows::hs_drill_slot);
    char want[400];
    l10n::Fmt(want, sizeof(want), l10n::T("Save: %s"), slot.c_str());
    const std::string line = coop::text::ToUtf8(shown);
    if (line != want) return Say(WindowEnd::Fail, "the line naming the save says '%s', not '%s'", line.c_str(), want);
    UE_LOGI("hs_drill: window: the line under the title says '%s'", line.c_str());
    return {};
}

// The answers' leg: the line is read and photographed under each of kAnswers, made by posted clicks and characters. A run of a
// port forwarding game sets the port off the default, or a line with a fixed number would pass.
WindowVerdict AnswersLeg() {
    if (!HSS::IsOpen()) return Say(WindowEnd::Fail, "the window closed while its answers were changed");
    const Answers& now = kAnswers[g.state];
    switch (g.sub) {
        case Sub::ReadLine: {
            if (g.state == 0 && HSS::OpenPortGame() && coop::host_start::PlayerListenPort() == coop::net::kDefaultPort)
                return Say(WindowEnd::Invalid, "net.port is the default, so the line proves nothing (run with mp.py --port)");
            if (g.state == 0 && (!HSS::PasswordText().empty() || !coop::config::ResolveFlag(::coop::config_registry::rows::net_lobby_listed)))
                return Say(WindowEnd::Invalid, "the window did not open as a listed game with no password: the run's settings say otherwise");
            if (g.state == 0)
                if (const WindowVerdict v = JudgeSaveLine(); v.end != WindowEnd::Going) return v;
            const WindowVerdict v = JudgeLine(now);
            if (v.end != WindowEnd::Going) return v;
            g.sub = Sub::Shot;
            g.ticks = 0;
            return {};
        }
        case Sub::Shot:
            if (++g.ticks < kShotSettleTicks) return {};
            // A picture for a person; the verdict is the line's text.
            if (!harness::screenshot::CaptureNamed(now.shot)) UE_LOGW("hs_drill: the window's picture was not taken");
            if (++g.state == kAnswerCount) {
                g.phase = Phase::Done;
                return Say(WindowEnd::Done, "the window's key steps and its answers are done");
            }
            g.sub = Sub::Aim;
            g.ticks = 0;
            PC::Forget(g.aim);
            return {};
        case Sub::WaitFocus: {
            if (!HSS::PasswordFocused()) {
                if (++g.ticks >= kBoundTicks) return Say(WindowEnd::Invalid, "a click on the password box never gave it the keyboard");
                return {};
            }
            // From the end of the text (the click may have set the caret inside it): what it holds rubbed out, the new typed.
            const size_t held = HSS::PasswordText().size();   // ASCII, so a byte a character
            if (held && !GW::PostKeyPress(VK_END)) return NoWindow();
            for (size_t i = 0; i < held; ++i)
                if (!GW::PostChar(L'\b')) return NoWindow();
            for (const wchar_t* p = now.typed; *p; ++p)
                if (!GW::PostChar(*p)) return NoWindow();
            g.sub = Sub::WaitText;
            g.ticks = 0;
            return {};
        }
        case Sub::WaitText:
            if (HSS::PasswordText() != coop::text::ToUtf8(now.typed)) {
                if (++g.ticks >= kBoundTicks) return Say(WindowEnd::Invalid, "the characters posted to the password box never landed");
                return {};
            }
            g.sub = Sub::ReadLine;
            return {};
        default: {
            // The step to this state from the one before: the tick, or the password box.
            const bool tick = now.listed != kAnswers[g.state - 1].listed;
            bool released = false;
            const WindowVerdict v = Click("the answers", tick ? HSS::ListedButton() : HSS::PasswordBox(),
                                          tick ? "the Show in the server browser tick" : "the password box", released);
            if (released) {
                g.sub = tick ? Sub::WaitKey : Sub::WaitFocus;
                g.ticks = 0;
                g.settleFrom = GT::DrainSerial();
            }
            return v;
        }
        case Sub::WaitKey:
            // The release is with the game's queue: its click has run once the drains after it have.
            if (GT::DrainSerial() >= g.settleFrom + kSettlePasses) g.sub = Sub::ReadLine;
            return {};
    }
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
        UE_LOGI("hs_drill: window: the name box reads '%s'; the %s begin", g.firstName.c_str(),
                RowsArm() ? "drop-downs' steps" : "key steps");
    }
    if (RowsArm()) {
        const WindowVerdict v = RowsTick();
        if (v.end == WindowEnd::Done) g.phase = Phase::Done;
        return v;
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
        case Phase::Answers:      return AnswersLeg();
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

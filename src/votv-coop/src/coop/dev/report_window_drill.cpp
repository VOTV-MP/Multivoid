// coop/dev/report_window_drill.cpp -- see coop/dev/report_window_drill.h. The arm, the waits and the posted inputs; the steps
// are report_window_drill_steps.cpp.

#include "coop/dev/report_window_drill.h"
#include "report_window_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_cursor.h"
#include "coop/dev/game_window.h"
#include "coop/dev/menu_proceed.h"
#include "coop/dev/posted_click.h"
#include "coop/session/shutdown.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/world_identity.h"
#include "ui/native_dialog.h"
#include "ui/native_keys.h"
#include "ui/native_pointer.h"
#include "ui/native_surface.h"
#include "ui/settings_check_dialog.h"

#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::report_window_drill {
namespace {

namespace RV = coop::rig_verdict;
namespace GT = ue_wrap::game_thread;
namespace GW = coop::dev::game_window;
namespace PC = coop::dev::posted_click;
namespace ND = ui::native_dialog;
namespace WI = ue_wrap::world_identity;

constexpr const char* kTag = "report-window";

enum class Arm { Off, On, Picture, EscapeNotTaken, AsideAnswers, EnterKept, EnterAlways };

Arm WhichArm() {
    static const Arm a = [] {
        const std::string s = coop::config::ResolveEnum(::coop::config_registry::rows::report_window_drill);
        if (s == "on") return Arm::On;
        if (s == "picture") return Arm::Picture;
        if (s == "escape_not_taken") return Arm::EscapeNotTaken;
        if (s == "aside_answers") return Arm::AsideAnswers;
        if (s == "enter_kept") return Arm::EnterKept;
        if (s == "enter_always") return Arm::EnterAlways;
        return Arm::Off;
    }();
    return a;
}

// The step under way (the drill's thread only).
int         g_step = 0;
const char* g_stepName = "start";

// Whether a message of `msg` still waits in the game window's queue. Game thread.
bool Pending(unsigned msg) {
    MSG m;
    HWND w = GW::GameWindow();
    return w && ::PeekMessageW(&m, w, msg, msg, PM_NOREMOVE) != 0;
}

}  // namespace

bool Disabled(Fix fix) {
    const Arm a = WhichArm();
    return (fix == Fix::EscapeTaken && a == Arm::EscapeNotTaken) || (fix == Fix::AsideUnkeyed && a == Arm::AsideAnswers) ||
           (fix == Fix::EnterPasses && a == Arm::EnterKept) || (fix == Fix::EnterOnlyToBoxes && a == Arm::EnterAlways);
}

namespace detail {

bool Q(const std::function<bool()>& f) {
    return GT::RunAndWait([&](std::atomic<int>& answer) { answer.store(f() ? 1 : 2); }) == 1;
}

void Drain() {
    Q([] { return true; });
    Q([] { return true; });
}

void Step(int number, const char* name) {
    g_step = number;
    g_stepName = name;
}

bool Say(RV::Outcome outcome, const char* fmt, ...) {
    char buf[320];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    RV::Say(kTag, outcome, "step %d (%s): %s", g_step, g_stepName, buf);
    return false;
}

bool WaitUntil(const char* what, const std::function<bool()>& cond) {
    const uint64_t start = ::GetTickCount64();
    while (!Q(cond)) {
        if (coop::shutdown::IsShuttingDown()) return Say(RV::Outcome::Invalid, "the game is shutting down, waiting for %s", what);
        if (::GetTickCount64() - start > kBoundMs) return Say(RV::Outcome::Invalid, "timed out waiting for %s", what);
        ::Sleep(50);
    }
    return true;
}

bool PostKey(unsigned vk) {
    const uint32_t before = ui::native_keys::ModalKeysSeen();
    bool posted = false;
    Q([&] { posted = GW::PostKeyPress(vk); return true; });
    if (!posted) return Say(RV::Outcome::Invalid, "the game window was not found to post the key to");
    if (!WaitUntil("the window to see the posted key and its release",
                   [&] { return ui::native_keys::ModalKeysSeen() != before && !Pending(WM_KEYUP); }))
        return false;
    Drain();
    return true;
}

bool PostText(const wchar_t* text) {
    bool posted = true;
    Q([&] {
        for (const wchar_t* p = text; *p && posted; ++p) posted = GW::PostChar(*p);
        return true;
    });
    if (!posted) return Say(RV::Outcome::Invalid, "the game window was not found to post the characters to");
    if (!WaitUntil("the window to read the posted characters", [] { return !Pending(WM_CHAR); })) return false;
    Drain();
    return true;
}

bool Click(const std::function<void*()>& widgetOf, const char* what) {
    enum class S { Aim, Down, Land, Handled };
    PC::Aim aim;
    S state = S::Aim;
    bool done = false;
    const char* failed = nullptr;
    Q([] { ui::native_pointer::Hold(); return true; });
    const uint64_t start = ::GetTickCount64();
    while (!done && !failed) {
        if (::GetTickCount64() - start > kBoundMs) {
            failed = "timed out waiting for the click";
            break;
        }
        Q([&] {
            if (state == S::Handled) {
                if (!PC::ClickHandled(aim)) return true;
                failed = PC::LostClick(false);
                done = failed == nullptr;
                return true;
            }
            void* const w = widgetOf();
            if (!w) { failed = "there is no such widget to press"; return true; }
            switch (state) {
            case S::Aim:
                switch (PC::AimAtWidget(aim, w)) {
                case PC::Aimed::Wait:     break;
                case PC::Aimed::NoWindow: failed = "the game window was not found to post to"; break;
                case PC::Aimed::Covered:  failed = PC::kCoveredText; break;
                case PC::Aimed::On:       state = S::Down; break;
                }
                break;
            case S::Down:
                switch (PC::PostDown(aim, w)) {
                case PC::Pressed::Sent:     state = S::Land; break;
                case PC::Pressed::Moved:    state = S::Aim; break;
                case PC::Pressed::NoWindow: failed = "the game window was not found to post to"; break;
                }
                break;
            case S::Land:
                switch (PC::AwaitPress(aim, w, what)) {
                case PC::Landing::Wait:   break;
                case PC::Landing::Landed:
                    if (PC::PostUp(aim)) state = S::Handled;
                    else failed = "the game window was not found to post to";
                    break;
                case PC::Landing::Lost:   state = S::Aim; break;
                case PC::Landing::GaveUp: failed = PC::kNeverPressedText; break;
                }
                break;
            case S::Handled: break;
            }
            return true;
        });
        ::Sleep(30);
    }
    Q([] { ui::native_pointer::Release(); return true; });
    if (failed) return Say(RV::Outcome::Invalid, "clicking %s: %s", what, failed);
    Drain();
    return true;
}

}  // namespace detail

DWORD WINAPI Thread(LPVOID) {
    using namespace detail;
    const Arm arm = WhichArm();
    if (arm == Arm::Off) return 0;
    const std::string armName = coop::config::ResolveEnum(::coop::config_registry::rows::report_window_drill);
    // The game's main menu, as the other menu drills wait for it, and the settings check of this run behind it: its dialog
    // would stand over the window.
    if (!WaitUntil("the main menu world, ready", [] {
            void* const menu = ue_wrap::ui_menu::GamemodeMenu();
            return WI::CurrentWorldKind() == WI::WorldKind::Other && ui::native_surface::ViewportReady() && menu &&
                   !ue_wrap::ui_menu::IsPauseInstance(menu) &&
                   (!coop::dev::menu_proceed::Armed() || coop::dev::menu_proceed::Ready());
        }) ||
        !WaitUntil("the settings check of this run", [] { return ui::settings_check_dialog::DevChecks() != 0; }))
        return 0;
    UE_LOGI("report_window_drill: arm %s", armName.c_str());
    bool cursor = false, dialog = false;
    Q([&] {
        coop::dev::drill_cursor::EnsureInstalled();
        cursor = coop::dev::drill_cursor::Installed();
        ND::Close("settings_check");
        dialog = ND::IsOpen();
        return true;
    });
    if (!cursor) {
        Say(RV::Outcome::Invalid, "the drill cursor is not installed: run with drill_cursor=1");
        return 0;
    }
    if (dialog) {
        Say(RV::Outcome::Invalid, "another dialog is up at the start");
        return 0;
    }
    if (!Steps(arm == Arm::Picture)) return 0;
    RV::Say(kTag, RV::Outcome::Pass, arm == Arm::Picture ? "the window was opened, typed into and held for its picture"
                                                        : "all eight steps held");
    return 0;
}

}  // namespace coop::dev::report_window_drill

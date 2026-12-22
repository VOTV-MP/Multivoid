// coop/dev/direct_password_drill.cpp -- see coop/dev/direct_password_drill.h.

#include "coop/dev/direct_password_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/game_window.h"
#include "coop/dev/posted_click.h"
#include "coop/net/end_reason.h"
#include "coop/session/join_progress.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/session_manager.h"
#include "ui/browser_input_screens.h"
#include "ui/end_reason_dialog.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_pointer.h"
#include "ui/password_catcher.h"
#include "ui/server_browser_surface.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::direct_password_drill {
namespace {

namespace RV  = coop::rig_verdict;
namespace PC  = coop::dev::posted_click;
namespace GW  = coop::dev::game_window;
namespace BIS = ui::browser_input_screens;
namespace JP  = coop::join_progress;
namespace sm  = coop::session_manager;

constexpr const char* kTag = "direct-password";
constexpr BIS::Kind   kKind = BIS::Kind::DirectConnect;
// A password the rig's host does not hold (the host's is its own row; the drill's host runs any other value).
constexpr char kWrongPassword[] = "wrong-horse-battery";
// Every wait is bounded from its own start: past it the drill is INVALID and says what it waited on. PASS and FAIL are
// events. The state log runs until the same bound counted from the click.
constexpr uint64_t kBoundMs = 90000;

enum class Arm { Off, Missing, Wrong };

Arm WhichArm() {
    static const Arm a = [] {
        const std::string s = coop::config::ResolveEnum(::coop::config_registry::rows::direct_password_drill);
        return s == "missing" ? Arm::Missing : s == "wrong" ? Arm::Wrong : Arm::Off;
    }();
    return a;
}

const char* ArmName() { return WhichArm() == Arm::Wrong ? "wrong" : "missing"; }

enum class Step { WaitReady, WaitBrowser, WaitInput, Aim, Down, Up, WaitFocus, WaitClearAddress, WaitAddress, WaitSecond,
                  WaitClearPassword, WaitPassword, WaitRefusal, Observe, Done };

const char* StepWaits(Step s) {
    switch (s) {
    case Step::WaitReady:    return "the Join a game button to be injected";
    case Step::WaitBrowser:  return "the browser to open";
    case Step::WaitInput:    return "the Join by IP window and its address box";
    case Step::Aim:          return "the posted pointer to be on the address box or the confirm button";
    case Step::Down:         return "the button-down message to be posted";
    case Step::Up:           return "the button-up message to be posted";
    case Step::WaitFocus:    return "the address box to hold the keyboard";
    case Step::WaitClearAddress:  return "the address box to empty";
    case Step::WaitClearPassword: return "the password box to empty";
    case Step::WaitAddress:  return "the address box to read back the typed address";
    case Step::WaitSecond:   return "the password box to hold the keyboard after the posted Tab";
    case Step::WaitPassword: return "the password box to read back the typed password";
    case Step::WaitRefusal:  return "the join to end, and the window to come back";
    default:                 return "nothing";
    }
}

// Game thread only: Tick is called from the menu tick.
Step         g_step = Step::WaitReady;
uint64_t     g_stepMs = 0;
uint64_t     g_clickMs = 0;        // the confirm click's start: the state log's bound counts from it
void*        g_menu = nullptr;
PC::Aim      g_aim;
bool         g_onConfirm = false;  // the pointer walk and click in progress are the confirm button's, not the box's
std::string  g_address;
std::string  g_password;
bool         g_logged = false;     // a state line has been written
bool         g_closed = false;     // the confirm hid the window for the join (seen after the click)
int          g_reopenTicks = 0;    // ticks the window has been open again since
bool         g_lastDialog = false, g_lastArmed = false, g_lastDirect = false;

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

// Whether a message of `msg` is still waiting in the game window's queue: what was posted has been read once none is.
bool Pending(unsigned msg) {
    MSG m;
    HWND w = GW::GameWindow();
    return w && ::PeekMessageW(&m, w, msg, msg, PM_NOREMOVE) != 0;
}

// Posts `text` as window characters, or one Backspace per byte of it when `erase` is set (the way a player empties a box
// that holds a remembered value). False when the game window is not there to post to.
bool Post(const std::string& text, bool erase) {
    for (char c : text)
        if (erase ? !GW::PostKeyPress(VK_BACK) : !GW::PostChar(static_cast<wchar_t>(c))) return false;
    return true;
}

void* Target() { return g_onConfirm ? BIS::ConfirmButton(kKind) : BIS::FieldBox(kKind); }


// The three facts the catcher will decide on, said when any of them changes.
void LogStates() {
    const bool dialog = ui::end_reason_dialog::IsOpen();
    const bool armed = sm::CurrentJoinAttempt().route == sm::JoinRoute::DirectScreen;
    const bool direct = BIS::IsOpen();
    if (g_logged && dialog == g_lastDialog && armed == g_lastArmed && direct == g_lastDirect) return;
    g_logged = true;
    g_lastDialog = dialog;
    g_lastArmed = armed;
    g_lastDirect = direct;
    UE_LOGI("direct_password_drill: state -- end-reason modal pending=%d, direct-window attempt=%d, direct window open=%d",
            dialog ? 1 : 0, armed ? 1 : 0, direct ? 1 : 0);
}

// The verdict, said once; the state log goes on from here until its bound.
void Finish(RV::Outcome o, const char* what) {
    ui::native_pointer::Release();
    const char* word = o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID";
    RV::Say(kTag, o, "%s: %s", ArmName(), what);
    UE_LOGI("direct_password_drill: DIRECT PASSWORD %s %s -- %s", ArmName(), word, what);
    if (g_clickMs != 0) Go(Step::Observe);
    else Go(Step::Done);
}

// Judged every tick once the confirm click is posted: the END state, not the refusal's arrival. The catcher consumes the
// refusal before any notice is stashed, so a modal read here is one that opened. True when the verdict was said.
bool Judge() {
    const bool open = BIS::IsOpen();
    char what[400];
    if (ui::end_reason_dialog::IsOpen()) {
        JP::Notice notice;
        const char* id = JP::PeekNotice(notice) ? coop::net::Describe(notice.code).id : "?";
        std::snprintf(what, sizeof(what), "the end-reason modal opened for %s and the Join by IP window is %s", id,
                      open ? "open" : "not open");
        Finish(RV::Outcome::Fail, what);
        return true;
    }
    // The host wanted no password, or took the one given: the join went on past the handshake.
    const JP::View v = JP::Snapshot();
    if (v.phase > JP::Phase::Connecting || (v.phase == JP::Phase::Connecting && v.stage >= JP::Stage::Joining)) {
        Finish(RV::Outcome::Fail, "the host admitted the join: it asked for no password, or this one passed");
        return true;
    }
    if (!open) {
        g_closed = true;   // the confirm hid the window for the join
        g_reopenTicks = 0;
        return false;
    }
    // The click was read and the window never closed for a join: the confirm started nothing.
    if (!g_closed) {
        if (sm::CurrentJoinAttempt().route != sm::JoinRoute::DirectScreen && PC::ClickHandled(g_aim)) {
            const char* const lost = PC::LostClick();
            Finish(lost ? RV::Outcome::Invalid : RV::Outcome::Fail,
                   lost ? lost : "the confirm click was read and the Join by IP window armed no join");
            return true;
        }
        return false;
    }
    // Open again after the join closed it: drawn for 2 ticks with the modal closed, then its contents are judged.
    if (++g_reopenTicks < 2) return false;
    const std::string want = ui::password_catcher::Line(WhichArm() == Arm::Wrong);
    const std::string line = BIS::StatusText(kKind);
    const std::string address = BIS::FieldText(kKind);
    if (line != want || address != g_address) {
        std::snprintf(what, sizeof(what), "the window reopened with the line '%s' (expected '%s') and the address '%s' "
                      "(expected '%s')", line.c_str(), want.c_str(), address.c_str(), g_address.c_str());
        Finish(RV::Outcome::Fail, what);
        return true;
    }
    std::snprintf(what, sizeof(what), "the window reopened with the line '%s' and the address '%s', and the end-reason "
                  "modal never opened (password box focused=%d)", line.c_str(), address.c_str(),
                  BIS::SecondFieldFocused(kKind) ? 1 : 0);
    Finish(RV::Outcome::Pass, what);
    return true;
}

}  // namespace

bool CatcherOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::password_catcher_off);
    return s;
}

void Tick(void* menu) {
    if (WhichArm() == Arm::Off || g_step == Step::Done) return;
    if (g_step == Step::Observe) {
        LogStates();
        if (::GetTickCount64() - g_clickMs > kBoundMs) Go(Step::Done);
        return;
    }
    if (g_stepMs == 0) {
        // The bound starts at the first menu tick, so a button that never comes is an INVALID and not a silent wait.
        UE_LOGI("direct_password_drill: arm %s -- waiting for the Join a game button", ArmName());
        Go(Step::WaitReady);
    }
    if (g_step != Step::WaitReady && menu != g_menu) {
        Finish(RV::Outcome::Invalid, "the menu was rebuilt under the drill");
        return;
    }
    if (::GetTickCount64() - g_stepMs > kBoundMs) {
        if (g_step == Step::WaitReady) Finish(RV::Outcome::Invalid, "the Join a game button was never injected");
        else Finish(RV::Outcome::Invalid, (std::string("timed out waiting for ") + StepWaits(g_step)).c_str());
        return;
    }

    switch (g_step) {
    case Step::WaitReady:
        if (!coop::multiplayer_menu::IsInjectedInto(menu)) return;
        g_menu = menu;
        g_address = coop::config::ResolveString(::coop::config_registry::rows::net_peer) + ":" +
                    std::to_string(coop::config::ResolveInt(::coop::config_registry::rows::net_port));
        g_password = WhichArm() == Arm::Wrong ? kWrongPassword : "";
        UE_LOGI("direct_password_drill: arm %s -- opening the browser the way the Join a game button does, then the Join by "
                "address window, for %s", ArmName(), g_address.c_str());
        ui::server_browser_surface::Open();
        Go(Step::WaitBrowser);
        return;

    case Step::WaitBrowser:
        if (!ui::server_browser_surface::IsOpen()) return;
        BIS::Open(kKind);
        Go(Step::WaitInput);
        return;

    case Step::WaitInput:
        if (!BIS::IsOpen() || !BIS::FieldBox(kKind) || !BIS::ConfirmButton(kKind)) return;
        PC::Forget(g_aim);
        Go(Step::Aim);
        return;

    case Step::Aim:
        switch (PC::AimAtWidget(g_aim, Target())) {
        case PC::Aimed::Wait:     return;
        case PC::Aimed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        case PC::Aimed::Covered:  Finish(RV::Outcome::Invalid, PC::kCoveredText); return;
        case PC::Aimed::On:       Go(Step::Down); return;
        }
        return;

    case Step::Down:
        switch (PC::PostDown(g_aim, Target())) {
        case PC::Pressed::Sent:     break;
        case PC::Pressed::Moved:    Go(Step::Aim); return;
        case PC::Pressed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        }
        Go(Step::Up);
        return;

    case Step::Up:
        switch (PC::AwaitPress(g_aim, Target(), g_onConfirm ? "the confirm button" : "the text box")) {
        case PC::Landing::Wait:   return;
        case PC::Landing::Lost:   Go(Step::Aim); return;
        case PC::Landing::GaveUp: Finish(RV::Outcome::Invalid, PC::kNeverPressedText); return;
        case PC::Landing::Landed: break;
        }
        if (!PC::PostUp(g_aim)) { Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return; }
        if (g_onConfirm) {
            g_clickMs = ::GetTickCount64();
            Go(Step::WaitRefusal);
        } else {
            Go(Step::WaitFocus);
        }
        return;

    case Step::WaitFocus:
        if (!BIS::FieldFocused(kKind)) return;
        // The box holds the remembered address and the click left the caret at its end: empty it with Backspaces, then type.
        if (!Post(BIS::FieldText(kKind), true)) { Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return; }
        Go(Step::WaitClearAddress);
        return;

    case Step::WaitClearAddress:
        if (!BIS::FieldText(kKind).empty()) {
            if (!Pending(WM_KEYUP))
                Finish(RV::Outcome::Invalid, ("the Backspaces left '" + BIS::FieldText(kKind) + "' in the address box").c_str());
            return;
        }
        if (!Post(g_address, false)) { Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return; }
        Go(Step::WaitAddress);
        return;

    case Step::WaitAddress:
        if (BIS::FieldText(kKind) != g_address) {
            if (!Pending(WM_CHAR))
                Finish(RV::Outcome::Invalid, ("the typed address did not land: the box reads '" + BIS::FieldText(kKind) + "'").c_str());
            return;
        }
        // Both arms go to the password box: `wrong` types into it, `missing` proves it holds nothing, so a remembered
        // password never rides along.
        if (!GW::PostKeyPress(VK_TAB)) { Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return; }
        Go(Step::WaitSecond);
        return;

    case Step::WaitSecond:
        if (!BIS::SecondFieldFocused(kKind)) return;
        if (!Post(BIS::SecondFieldText(kKind), true)) { Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return; }
        Go(Step::WaitClearPassword);
        return;

    case Step::WaitClearPassword:
        if (!BIS::SecondFieldText(kKind).empty()) {
            if (!Pending(WM_KEYUP))
                Finish(RV::Outcome::Invalid, "the Backspaces left text in the password box");
            return;
        }
        if (!Post(g_password, false)) { Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return; }
        Go(Step::WaitPassword);
        return;

    case Step::WaitPassword:
        if (BIS::SecondFieldText(kKind) != g_password) {
            if (!Pending(WM_CHAR))
                Finish(RV::Outcome::Invalid, ("the typed password did not land: the box reads '" + BIS::SecondFieldText(kKind) + "'").c_str());
            return;
        }
        g_onConfirm = true;
        PC::Forget(g_aim);
        Go(Step::Aim);
        return;

    case Step::WaitRefusal:
        LogStates();
        Judge();
        return;

    default:
        return;
    }
}

}  // namespace coop::dev::direct_password_drill

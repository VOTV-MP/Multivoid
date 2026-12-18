// coop/dev/text_field_drill.cpp -- see coop/dev/text_field_drill.h.

#include "coop/dev/text_field_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/game_window.h"
#include "coop/dev/posted_click.h"
#include "coop/session/rig_verdict.h"
#include "ui/browser_input_screens.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_keys.h"
#include "ui/native_pointer.h"
#include "ui/server_browser_surface.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstdint>
#include <string>

namespace coop::dev::text_field_drill {
namespace {

namespace RV  = coop::rig_verdict;
namespace PC  = coop::dev::posted_click;
namespace GW  = coop::dev::game_window;
namespace BIS = ui::browser_input_screens;
namespace NK  = ui::native_keys;
namespace GT  = ue_wrap::game_thread;

constexpr const char*   kTag = "text-field";
constexpr BIS::Kind     kKind = BIS::Kind::DirectConnect;
constexpr wchar_t       kTyped[] = L"127.0.0.1:1";
constexpr wchar_t       kTypedSecond[] = L"hunter2";   // the tab arm's text for the second box
// Every wait on the game window is bounded, counted from the step's own start: past it the drill is INVALID and says
// what it waited on. The verdicts PASS and FAIL are never a clock.
constexpr uint64_t kBoundMs = 90000;

enum class Arm { Off, Enter, Escape, Ok, Tab };

Arm WhichArm() {
    static const Arm a = [] {
        const std::string s = coop::config::ResolveEnum(::coop::config_registry::rows::text_field_drill);
        return s == "enter" ? Arm::Enter : s == "escape" ? Arm::Escape : s == "ok" ? Arm::Ok : s == "tab" ? Arm::Tab
                                                                                                          : Arm::Off;
    }();
    return a;
}

const char* ArmName() {
    switch (WhichArm()) {
    case Arm::Enter:  return "enter";
    case Arm::Ok:     return "ok";
    case Arm::Tab:    return "tab";
    default:          return "escape";
    }
}

// The arms that end on the screen's confirm: Enter in the box, or a click on OK.
bool ConfirmArm() { return WhichArm() == Arm::Enter || WhichArm() == Arm::Ok; }

enum class Step { WaitReady, WaitBrowser, WaitInput, Aim, Down, Up, WaitFocus, WaitText, WaitKeyRead,
                  WaitSecond, WaitSecondText, Done };

const char* StepWaits(Step s) {
    switch (s) {
    case Step::WaitReady:   return "the Join a game button to be injected";
    case Step::WaitBrowser: return "the browser to open";
    case Step::WaitInput:   return "the Join by address window and its address box";
    case Step::Aim:         return "the posted pointer to be on the address box or the OK button";
    case Step::Down:        return "the button-down message to be posted";
    case Step::Up:          return "the button-up message to be posted";
    case Step::WaitFocus:   return "the address box to hold the keyboard";
    case Step::WaitText:    return "the address box to read back the typed text";
    case Step::WaitKeyRead: return "the window to read the posted key or the click's release";
    case Step::WaitSecond:     return "the second box to hold the keyboard after the posted Tab";
    case Step::WaitSecondText: return "the second box to read back the typed text";
    case Step::Done:        return "nothing";
    }
    return "?";
}

// Game thread only: Tick is called from the menu tick.
Step         g_step = Step::WaitReady;
uint64_t     g_stepMs = 0;
void*        g_menu = nullptr;
PC::Aim      g_aim;
std::string  g_expected;        // the box's text once the typing is read back: its prefill plus the typed address
std::string  g_expectedSecond;  // the tab arm: the second box's text once its typing is read back
bool         g_keyRead = false;       // the posted key-up has left the window's queue
uint64_t     g_readSerial = 0;        // GT::DrainSerial() when it was seen to have
uint32_t     g_pressBefore = 0;       // ui/native_keys' press count when the Escape was posted
bool         g_confirmed = false;
std::string  g_confirmedText;
bool         g_clickOk = false;       // the pointer walk and click in progress are the OK button's, not the box's

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

// Says the verdict and gives the pointer back to the OS, whatever it is.
void Finish(RV::Outcome o, const char* what) {
    ui::native_pointer::Release();
    RV::Say(kTag, o, "%s: %s", ArmName(), what);
    Go(Step::Done);
}

// Whether a message of `msg` is still waiting in the game window's queue: what was posted has been read once none is.
// The engine handles a key after the window procedure has read it, within the same frame and before the menu widget's
// tick, so a tick that finds none pending sees the key's effects.
bool Pending(unsigned msg) {
    MSG m;
    HWND w = GW::GameWindow();
    return w && ::PeekMessageW(&m, w, msg, msg, PM_NOREMOVE) != 0;
}

// The message whose leaving the window's queue says the input was read: the key-up of a key, the button-up of a click.
unsigned ReleaseMsg() { return WhichArm() == Arm::Ok ? WM_LBUTTONUP : WM_KEYUP; }

// The arms' ends, asked every tick once the key or the click is posted. True when the verdict was said.
bool Judge() {
    if (ConfirmArm()) {
        if (g_confirmed) {
            if (g_confirmedText == g_expected) Finish(RV::Outcome::Pass, "the screen's confirm read the typed address");
            else Finish(RV::Outcome::Fail, ("the confirm read '" + g_confirmedText + "', expected '" + g_expected + "'").c_str());
            return true;
        }
        // The commit's callback (Enter) and the click's delegate call (OK) are both handled on the game thread's way out
        // of the message that raised them: a drain that began after the release was seen to leave the queue has run
        // them, so a confirm that has not come by then never will.
        if (g_keyRead && GT::DrainSerial() > g_readSerial) {
            Finish(RV::Outcome::Fail, WhichArm() == Arm::Ok ? "the click on OK was read and the screen's confirm never came"
                                                           : "Enter was read and the screen's confirm never came");
            return true;
        }
        return false;
    }
    if (g_confirmed) {
        Finish(RV::Outcome::Fail, "Escape was pressed and the text was confirmed");
        return true;
    }
    if (!BIS::IsOpen()) {
        Finish(RV::Outcome::Fail, "Escape closed the Join by address window");
        return true;
    }
    // The Escape is handled once its release edge has been taken by a screen (ui/native_keys): the press arrived and no
    // press is in progress.
    uint32_t press = 0;
    if (NK::PressCount() == g_pressBefore || NK::EscapeDown(press)) return false;
    if (BIS::FieldFocused(kKind)) {
        Finish(RV::Outcome::Fail, "Escape was read and the box still holds the keyboard");
        return true;
    }
    if (BIS::FieldText(kKind) != g_expected) {
        Finish(RV::Outcome::Fail, ("Escape changed the box text to '" + BIS::FieldText(kKind) + "', expected '" + g_expected + "'").c_str());
        return true;
    }
    Finish(RV::Outcome::Pass, "Escape left the box, its text stayed and the Join by address window stayed open");
    return true;
}

}  // namespace

bool CommitOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::text_field_commit_off);
    return s;
}

bool EscapeTakeOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::text_field_escape_take_off);
    return s;
}

bool InputScreensBindOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::input_screens_bind_off);
    return s;
}

bool TakeConfirm(const std::string& text) {
    if (WhichArm() == Arm::Off || g_step == Step::Done) return false;
    g_confirmed = true;
    g_confirmedText = text;
    return true;
}

void Tick(void* menu) {
    if (WhichArm() == Arm::Off || g_step == Step::Done) return;
    if (g_step != Step::WaitReady && menu != g_menu) {
        Finish(RV::Outcome::Invalid, "the menu was rebuilt under the drill");
        return;
    }
    if (::GetTickCount64() - g_stepMs > kBoundMs && g_stepMs != 0) {
        Finish(RV::Outcome::Invalid, (std::string("timed out waiting for ") + StepWaits(g_step)).c_str());
        return;
    }

    switch (g_step) {
    case Step::WaitReady:
        // The button is part of the way a player opens the browser, so it must exist before the browser opens.
        if (!coop::multiplayer_menu::IsInjectedInto(menu)) return;
        g_menu = menu;
        UE_LOGI("text_field_drill: arm %s -- opening the browser the way the Join a game button does",
                ArmName());
        ui::server_browser_surface::Open();
        Go(Step::WaitBrowser);
        return;

    case Step::WaitBrowser:
        if (!ui::server_browser_surface::IsOpen()) return;
        BIS::Open(kKind);
        Go(Step::WaitInput);
        return;

    case Step::WaitInput:
        if (!BIS::IsOpen() || !BIS::FieldBox(kKind)) return;
        PC::Forget(g_aim);
        Go(Step::Aim);
        return;

    case Step::Aim:
        switch (PC::AimAtWidget(g_aim, g_clickOk ? BIS::ConfirmButton(kKind) : BIS::FieldBox(kKind))) {
        case PC::Aimed::Wait:     return;
        case PC::Aimed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        case PC::Aimed::Covered:  Finish(RV::Outcome::Invalid, PC::kCoveredText); return;
        case PC::Aimed::On:       Go(Step::Down); return;
        }
        return;

    case Step::Down:
        switch (PC::PostDown(g_aim, g_clickOk ? BIS::ConfirmButton(kKind) : BIS::FieldBox(kKind))) {
        case PC::Pressed::Sent:     break;
        case PC::Pressed::Moved:    Go(Step::Aim); return;
        case PC::Pressed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        }
        // The release is posted on the next tick: the press is the drill's own state, and the messages reach the window
        // in order.
        Go(Step::Up);
        return;

    case Step::Up:
        if (!PC::PostUp(g_aim)) { Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return; }
        // The box's click waits for the keyboard; the OK button's click is the drill's last input.
        Go(g_clickOk ? Step::WaitKeyRead : Step::WaitFocus);
        return;

    case Step::WaitFocus: {
        if (!BIS::FieldFocused(kKind)) return;
        // What the box holds before the typing (the last address tried), so the read-back is judged against it.
        g_expected = BIS::FieldText(kKind);
        for (const wchar_t* p = kTyped; *p; ++p) {
            if (!GW::PostChar(*p)) { Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return; }
            g_expected += static_cast<char>(*p);
        }
        Go(Step::WaitText);
        return;
    }

    case Step::WaitText: {
        if (BIS::FieldText(kKind) != g_expected) {
            // The characters are read, and handled, once none is left in the window's queue: a box that still differs
            // then never took them, which is the verdict, not a wait.
            if (!Pending(WM_CHAR))
                Finish(RV::Outcome::Fail, ("the typed characters did not land: the box reads '" + BIS::FieldText(kKind) +
                                           "', expected '" + g_expected + "'").c_str());
            return;
        }
        if (WhichArm() == Arm::Ok) {
            // The player's other way to confirm: the pointer walks to the OK button and clicks it.
            UE_LOGI("text_field_drill: the box reads '%s' -- walking the pointer to the OK button", g_expected.c_str());
            g_clickOk = true;
            PC::Forget(g_aim);
            Go(Step::Aim);
            return;
        }
        if (WhichArm() == Arm::Tab) {
            // The keyboard route to the second box: Tab, posted as the window's own key messages.
            if (!GW::PostKeyPress(VK_TAB)) { Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return; }
            UE_LOGI("text_field_drill: the box reads '%s' -- posted vk=0x%02X as WM_KEYDOWN + WM_KEYUP", g_expected.c_str(),
                    static_cast<unsigned>(VK_TAB));
            Go(Step::WaitSecond);
            return;
        }
        const unsigned vk = WhichArm() == Arm::Enter ? VK_RETURN : VK_ESCAPE;
        g_pressBefore = NK::PressCount();
        if (!GW::PostKeyPress(vk)) { Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return; }
        UE_LOGI("text_field_drill: the box reads '%s' -- posted vk=0x%02X as WM_KEYDOWN + WM_KEYUP", g_expected.c_str(),
                vk);
        Go(Step::WaitKeyRead);
        return;
    }

    case Step::WaitKeyRead:
        if (Judge()) return;
        // The posted press and release are in the window's queue until the game's own pump reads them; once none is
        // waiting the key or the click has been processed, and the drains that begin after this one have run what it
        // posted.
        if (!g_keyRead && !Pending(ReleaseMsg())) {
            g_keyRead = true;
            g_readSerial = GT::DrainSerial();
        }
        return;

    case Step::WaitSecond:
        if (BIS::SecondFieldFocused(kKind)) {
            // What the second box holds before the typing (it opens empty), so the read-back is judged against it.
            g_expectedSecond = BIS::SecondFieldText(kKind);
            for (const wchar_t* p = kTypedSecond; *p; ++p) {
                if (!GW::PostChar(*p)) { Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return; }
                g_expectedSecond += static_cast<char>(*p);
            }
            Go(Step::WaitSecondText);
            return;
        }
        // The Tab is handled once its release edge has been taken on a menu tick: the key-up has left the window's queue
        // and a drain has begun since. A second box that does not hold the keyboard by then never will.
        if (!g_keyRead) {
            if (!Pending(WM_KEYUP)) {
                g_keyRead = true;
                g_readSerial = GT::DrainSerial();
            }
            return;
        }
        if (GT::DrainSerial() > g_readSerial)
            Finish(RV::Outcome::Fail, "Tab was read and the second box never took the keyboard");
        return;

    case Step::WaitSecondText:
        if (BIS::SecondFieldText(kKind) != g_expectedSecond) {
            if (!Pending(WM_CHAR))
                Finish(RV::Outcome::Fail, ("the characters typed after Tab did not land in the second box: it reads '" +
                                           BIS::SecondFieldText(kKind) + "', expected '" + g_expectedSecond + "'").c_str());
            return;
        }
        if (BIS::FieldText(kKind) != g_expected) {
            Finish(RV::Outcome::Fail, ("Tab changed the first box to '" + BIS::FieldText(kKind) + "', expected '" +
                                       g_expected + "'").c_str());
            return;
        }
        Finish(RV::Outcome::Pass, "Tab moved the keyboard to the second box, which holds the second text");
        return;

    case Step::Done:
        return;
    }
}

}  // namespace coop::dev::text_field_drill

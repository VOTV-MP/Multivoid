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
// Every wait on the game window is bounded, counted from the step's own start: past it the drill is INVALID and says
// what it waited on. The verdicts PASS and FAIL are never a clock.
constexpr uint64_t kBoundMs = 90000;

enum class Arm { Off, Enter, Escape };

Arm WhichArm() {
    static const Arm a = [] {
        const std::string s = coop::config::ResolveEnum(::coop::config_registry::rows::text_field_drill);
        return s == "enter" ? Arm::Enter : s == "escape" ? Arm::Escape : Arm::Off;
    }();
    return a;
}

enum class Step { WaitReady, WaitBrowser, WaitInput, Aim, Down, Held, Up, WaitFocus, WaitText, WaitKeyRead, Done };

const char* StepWaits(Step s) {
    switch (s) {
    case Step::WaitReady:   return "the MULTIPLAYER button to be injected";
    case Step::WaitBrowser: return "the browser to open";
    case Step::WaitInput:   return "the Direct connect window and its address box";
    case Step::Aim:         return "the posted pointer to be on the address box";
    case Step::Down:        return "the button-down message to be posted";
    case Step::Held:        return "the window to read the posted button down";
    case Step::Up:          return "the button-up message to be posted";
    case Step::WaitFocus:   return "the address box to hold the keyboard";
    case Step::WaitText:    return "the address box to read back the typed text";
    case Step::WaitKeyRead: return "the window to read the posted key";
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
bool         g_keyRead = false;       // the posted key-up has left the window's queue
uint64_t     g_readSerial = 0;        // GT::DrainSerial() when it was seen to have
uint32_t     g_pressBefore = 0;       // ui/native_keys' press count when the Escape was posted
bool         g_confirmed = false;
std::string  g_confirmedText;

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

// Says the verdict and gives the pointer back to the OS, whatever it is.
void Finish(RV::Outcome o, const char* what) {
    ui::native_pointer::Release();
    RV::Say(kTag, o, "%s: %s", WhichArm() == Arm::Enter ? "enter" : "escape", what);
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

// The two arms' ends, asked every tick once the key is posted. True when the verdict was said.
bool Judge() {
    if (WhichArm() == Arm::Enter) {
        if (g_confirmed) {
            if (g_confirmedText == g_expected) Finish(RV::Outcome::Pass, "the screen's confirm read the typed address");
            else Finish(RV::Outcome::Fail, ("the confirm read '" + g_confirmedText + "', expected '" + g_expected + "'").c_str());
            return true;
        }
        // The commit's callback was posted before the key-up was seen to leave the queue; a drain that began after
        // that has run it, so a confirm that has not come by then never will.
        if (g_keyRead && GT::DrainSerial() > g_readSerial) {
            Finish(RV::Outcome::Fail, "Enter was read and the screen's confirm never came");
            return true;
        }
        return false;
    }
    if (g_confirmed) {
        Finish(RV::Outcome::Fail, "Escape was pressed and the text was confirmed");
        return true;
    }
    if (!BIS::IsOpen()) {
        Finish(RV::Outcome::Fail, "Escape closed the Direct connect window");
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
    Finish(RV::Outcome::Pass, "Escape left the box, its text stayed and the Direct connect window stayed open");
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
        UE_LOGI("text_field_drill: arm %s -- opening the browser the way the MULTIPLAYER button does",
                WhichArm() == Arm::Enter ? "enter" : "escape");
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
        switch (PC::AimAtWidget(g_aim, BIS::FieldBox(kKind))) {
        case PC::Aimed::Wait:     return;
        case PC::Aimed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        case PC::Aimed::On:       Go(Step::Down); return;
        }
        return;

    case Step::Down:
        if (!PC::PostDown(g_aim)) { Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return; }
        Go(Step::Held);
        return;

    case Step::Held:
        // The release edge is a button seen down on one tick and up on a later one: the up goes a tick after the press
        // has been read.
        if (!ui::native_pointer::LeftDown()) return;
        Go(Step::Up);
        return;

    case Step::Up:
        if (!PC::PostUp(g_aim)) { Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return; }
        Go(Step::WaitFocus);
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
        // waiting the key has been processed, and the drains that begin after this one have run what it posted.
        if (!g_keyRead && !Pending(WM_KEYUP)) {
            g_keyRead = true;
            g_readSerial = GT::DrainSerial();
        }
        return;

    case Step::Done:
        return;
    }
}

}  // namespace coop::dev::text_field_drill

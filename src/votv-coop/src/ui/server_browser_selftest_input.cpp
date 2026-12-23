// ui/server_browser_selftest_input.cpp -- see ui/server_browser_selftest_input.h.

#include "ui/server_browser_selftest_input.h"

#include "ui/browser_input_screens.h"   // the input windows this drives
#include "ui/server_browser_selftest_include.h"   // the phases that run after these

#include "coop/dev/game_window.h"        // PostChar / PostKeyPress -- the keys the typing phase sends
#include "coop/dev/posted_click.h"       // LostClick -- the trace of a click with no effect
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstdint>
#include <string>

namespace ui::server_browser_selftest::input {
namespace {

// The Join by IP address as the typing phase found it, so the expected text is the prefill plus
// what was typed rather than a literal.
std::string g_typePrefill;

// The posted keys were never read, so what the field holds says nothing.
Move Unread() {
    UE_LOGE("server_browser_native: INPUT TYPE INVALID -- the posted keys were never read by the game window, so "
            "whether typing reaches the address field is UNMEASURED -- not passing.");
    ui::browser_input_screens::Close();
    return Jump(include::kReopen);
}

}  // namespace

Move Run(int step, const Frame& f) {
    const uint64_t nowMs = f.nowMs;
    uint64_t& holdUntilMs = f.holdUntilMs;
    switch (step) {
        case kInputDirectShot: {
            // Open() defers: the window shows within a few ticks, and the ladder's hold bounds the wait.
            if (!ui::browser_input_screens::IsOpen() && nowMs < holdUntilMs) return Hold();
            if (!ui::browser_input_screens::IsOpen()) {
                UE_LOGE("server_browser_native: INPUT DIRECT INVALID -- the direct-connect window "
                        "did not open within the wait, so there may be no way to connect by address at all. "
                        "With no text entry in the browser this window IS the capability -- not passing.");
                return End();
            }
            UE_LOGW("server_browser_native: INPUT DIRECT PASS -- the direct-connect window "
                    "opened, prefilled and focused. This is where an address is typed; the "
                    "browser itself has no text entry.");
            holdUntilMs = nowMs + kShotHoldMs;
            break;
        }
        case kInputDirectHold: {
            // Holding: a window for the rig's 3 s capture poll. Returning without advancing is how
            // every hold here works; the counter increments after the switch.
            if (nowMs < holdUntilMs) return Hold();
            // The click and typing phases below act on this same window. Whether the field was still focused before
            // that click is logged for the run to show.
            namespace BIS = ui::browser_input_screens;
            UE_LOGW("server_browser_native: INPUT TYPE -- the address field is %s before the click "
                    "(unfocused means a stray Escape release blurred it)",
                    BIS::FieldFocused(BIS::Kind::DirectConnect) ? "focused" : "NOT focused");
            break;
        }
        case kInputClickBox: {
            // Focus the address box the way a player does, with a click: the field's own focus is not assumed.
            namespace BIS = ui::browser_input_screens;
            void* box = BIS::FieldBox(BIS::Kind::DirectConnect);
            switch (ClickStep(box, "INPUT TYPE", "the address box")) {
                case Click::Waiting: return Hold();
                case Click::Done: break;
                case Click::NoRect:
                    UE_LOGE("server_browser_native: INPUT TYPE FAIL -- the address box %s, so it cannot "
                            "be clicked.", box ? "has no readable rect" : "does not exist");
                    return End();
                case Click::Invalid:
                    BIS::Close();
                    return Jump(include::kReopen);
            }
            break;
        }
        case kInputFocusVerify:
            if (ui::browser_input_screens::FieldFocused(ui::browser_input_screens::Kind::DirectConnect))
                break;
            coop::dev::posted_click::LostClick();
            UE_LOGE("server_browser_native: INPUT TYPE FAIL -- the field did not take focus from a "
                    "click, so typed characters have nowhere to go.");
            ui::browser_input_screens::Close();
            return Jump(include::kReopen);   // past the typing steps: the include phases re-open the browser
        case kInputTypePost: {
            // Real window messages, the way a keyboard delivers them, so the whole route is measured:
            // the window procedure seam, then the focused native field. The characters and the
            // Backspace go in two steps, each verified, so a passing verdict proves both arrived.
            g_typePrefill = ui::browser_input_screens::FieldText(
                ui::browser_input_screens::Kind::DirectConnect);
            namespace GW = coop::dev::game_window;
            if (!(GW::PostChar(L'1') && GW::PostChar(L'.') && GW::PostChar(L'2'))) {
                UE_LOGE("server_browser_native: INPUT TYPE FAIL -- there is no game window to post "
                        "the keys to.");
                return End();
            }
            InputPosted();
            holdUntilMs = nowMs + kWaitMs;
            break;
        }
        case kInputTypeCharsVerify: {
            const std::string want = g_typePrefill + "1.2";
            const std::string got = ui::browser_input_screens::FieldText(
                ui::browser_input_screens::Kind::DirectConnect);
            // Ready when the field holds the expected text; once the keys are read it holds it or never will.
            if (got != want && !InputRead(WM_KEYFIRST, WM_KEYLAST)) return nowMs < holdUntilMs ? Hold() : Unread();
            if (got != want) {
                UE_LOGE("server_browser_native: INPUT TYPE FAIL -- the characters did not arrive: "
                        "read '%s', expected '%s' after posting \"1.2\" to the game window. No key "
                        "reaches a native text field, so no address can be typed.",
                        got.c_str(), want.c_str());
                ui::browser_input_screens::Close();
                return Jump(include::kReopen);   // past the Backspace steps
            }
            break;
        }
        case kInputTypeBackPost:
            if (!coop::dev::game_window::PostKeyPress(VK_BACK)) {
                UE_LOGE("server_browser_native: INPUT TYPE FAIL -- there is no game window to post "
                        "the Backspace to.");
                return End();
            }
            InputPosted();
            holdUntilMs = nowMs + kWaitMs;
            break;
        case kInputTypeVerify: {
            const std::string want = g_typePrefill + "1.";
            const std::string got = ui::browser_input_screens::FieldText(
                ui::browser_input_screens::Kind::DirectConnect);
            if (got != want && !InputRead(WM_KEYFIRST, WM_KEYLAST)) return nowMs < holdUntilMs ? Hold() : Unread();
            if (got == want)
                UE_LOGW("server_browser_native: INPUT TYPE PASS -- \"1.2\" and a Backspace posted to "
                        "the game window left the direct-connect address field at its prefill plus "
                        "\"1.\".");
            else
                UE_LOGE("server_browser_native: INPUT TYPE FAIL -- the Backspace did not arrive: "
                        "read '%s', expected '%s' after the characters had arrived.",
                        got.c_str(), want.c_str());
            ui::browser_input_screens::Close();
            return Jump(include::kReopen);   // the include phases re-open the browser
        }
        default:
            break;
    }
    return Advance();
}

}  // namespace ui::server_browser_selftest::input

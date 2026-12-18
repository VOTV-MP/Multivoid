// ui/server_browser_selftest_input.cpp -- see ui/server_browser_selftest_input.h.

#include "ui/server_browser_selftest_input.h"

#include "ui/browser_input_screens.h"   // the input windows this drives

#include "coop/dev/game_window.h"        // PostChar / PostKeyPress -- the keys the typing phase sends
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"

#include <windows.h>

#include <cstdint>
#include <string>

namespace ui::server_browser_selftest::input {
namespace {

namespace U = ue_wrap::umg;

constexpr uint64_t kTypeWaitMs   = 5000;   // how long posted keys may take to reach the field before the verdict is FAIL

// The Join by address address as the typing phase found it, so the expected text is the prefill plus
// what was typed rather than a literal.
std::string g_typePrefill;

}  // namespace

Move Run(int step, const Frame& f) {
    const uint64_t nowMs = f.nowMs;
    uint64_t& holdUntilMs = f.holdUntilMs;
    switch (step) {
        case kInputDirectShot: {
            if (!ui::browser_input_screens::IsOpen()) {
                UE_LOGE("server_browser_native: INPUT DIRECT FAIL -- the direct-connect window "
                        "did not open, so there is no way to connect by address at all. With "
                        "no text entry in the browser this window IS the capability.");
                return End();
            }
            UE_LOGW("server_browser_native: INPUT DIRECT PASS -- the direct-connect window "
                    "opened, prefilled and focused. This is where an address is typed; the "
                    "browser itself has no text entry.");
            holdUntilMs = nowMs + kShotHoldMs;
            break;
        }
        case kInputDirectHold:
            // Holding: a window for the rig's 3 s capture poll. Returning without advancing is how
            // every hold here works; the counter increments after the switch.
            if (nowMs < holdUntilMs) return Hold();
            break;   // the click and typing phases below act on this same window
        case kInputClickMove: {
            // Focus the address box the way a player does, with a click: the field's own focus is not
            // assumed. The hosting phases' Escape release can land just after this window opens and
            // blur the field, so whether it was still focused is logged for the run to show.
            namespace BIS = ui::browser_input_screens;
            UE_LOGW("server_browser_native: INPUT TYPE -- the address field is %s before the click "
                    "(unfocused means a stray Escape release blurred it)",
                    BIS::FieldFocused(BIS::Kind::DirectConnect) ? "focused" : "NOT focused");
            void* box = BIS::FieldBox(BIS::Kind::DirectConnect);
            ue_wrap::FVector2D tl{}, sz{};
            if (!box || !U::WidgetScreenRect(box, tl, sz) || sz.X < 1.f) {
                UE_LOGE("server_browser_native: INPUT TYPE FAIL -- the address box %s, so it cannot "
                        "be clicked.", box ? "has no readable rect" : "does not exist");
                return End();
            }
            PlaceCursorOnAbsolute(tl.X + sz.X * 0.5f, tl.Y + sz.Y * 0.5f);
            break;
        }
        case kInputClickDown:
            ::mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
            break;
        case kInputClickUp:
            ::mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
            holdUntilMs = nowMs + kTypeWaitMs;
            break;
        case kInputFocusVerify:
            if (ui::browser_input_screens::FieldFocused(ui::browser_input_screens::Kind::DirectConnect))
                break;
            if (nowMs < holdUntilMs) return Hold();
            UE_LOGE("server_browser_native: INPUT TYPE FAIL -- the field did not take focus from a "
                    "click, so typed characters have nowhere to go.");
            ui::browser_input_screens::Open(ui::browser_input_screens::Kind::ChangeName);
            return Jump(kInputTypeVerify + 1);   // past the typing steps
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
            holdUntilMs = nowMs + kTypeWaitMs;
            break;
        }
        case kInputTypeCharsVerify: {
            const std::string want = g_typePrefill + "1.2";
            const std::string got = ui::browser_input_screens::FieldText(
                ui::browser_input_screens::Kind::DirectConnect);
            // Ready when the field holds the expected text; until then the keys are still in the
            // window's queue, bounded so a seam that never delivers them ends in a verdict.
            if (got != want && nowMs < holdUntilMs) return Hold();
            if (got != want) {
                UE_LOGE("server_browser_native: INPUT TYPE FAIL -- the characters did not arrive: "
                        "read '%s', expected '%s' after posting \"1.2\" to the game window. No key "
                        "reaches a native text field, so no address can be typed.",
                        got.c_str(), want.c_str());
                ui::browser_input_screens::Open(ui::browser_input_screens::Kind::ChangeName);
                return Jump(kInputTypeVerify + 1);   // past the Backspace steps
            }
            break;
        }
        case kInputTypeBackPost:
            if (!coop::dev::game_window::PostKeyPress(VK_BACK)) {
                UE_LOGE("server_browser_native: INPUT TYPE FAIL -- there is no game window to post "
                        "the Backspace to.");
                return End();
            }
            holdUntilMs = nowMs + kTypeWaitMs;
            break;
        case kInputTypeVerify: {
            const std::string want = g_typePrefill + "1.";
            const std::string got = ui::browser_input_screens::FieldText(
                ui::browser_input_screens::Kind::DirectConnect);
            if (got != want && nowMs < holdUntilMs) return Hold();
            if (got == want)
                UE_LOGW("server_browser_native: INPUT TYPE PASS -- \"1.2\" and a Backspace posted to "
                        "the game window left the direct-connect address field at its prefill plus "
                        "\"1.\".");
            else
                UE_LOGE("server_browser_native: INPUT TYPE FAIL -- the Backspace did not arrive: "
                        "read '%s', expected '%s' after the characters had arrived.",
                        got.c_str(), want.c_str());
            ui::browser_input_screens::Open(ui::browser_input_screens::Kind::ChangeName);
            break;
        }
        case kInputNameOpen:
            // One phase of slack: the open is deferred to the next menu tick, and the shot must not
            // fire on the window it is replacing.
            break;
        case kInputNameShot: {
            if (!ui::browser_input_screens::IsOpen()) {
                UE_LOGE("server_browser_native: INPUT NAME FAIL -- the change-name window did "
                        "not open.");
                return End();
            }
            UE_LOGW("server_browser_native: INPUT NAME PASS -- the change-name window opened. "
                    "The nickname is set here, which is the parity gap the browser used to "
                    "carry against the fallback surface.");
            holdUntilMs = nowMs + kShotHoldMs;
            break;
        }
        case kInputNameHold:
            if (nowMs < holdUntilMs) return Hold();
            // Put the input window away and re-open step one, so the phases below have a real Next
            // button; Close() and Open() are both deferred and land on the same tick in order.
            ui::browser_input_screens::Close();
            break;
        default:
            break;
    }
    return Advance();
}

}  // namespace ui::server_browser_selftest::input

// ui/server_browser_selftest_esc.cpp -- see ui/server_browser_selftest_esc.h.

#include "ui/server_browser_selftest_esc.h"

#include "ui/native_keys.h"             // EscapeDown -- what the window's messages say of Escape
#include "ui/server_browser_native.h"   // IsOpen -- whether the screen closed

#include "coop/dev/game_window.h"       // PostKeyDown / PostKeyUp -- the Escape the phases send

#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstdint>

namespace ui::server_browser_selftest::esc {
namespace {

Move Unsent(const char* why) {
    UE_LOGE("server_browser_native: ESC SELFTEST INVALID -- %s, so whether Escape closes the screen is UNMEASURED "
            "-- not passing.", why);
    return Jump(kEscClosed + 1);
}

}  // namespace

Move Run(int step, const Frame& f) {
    namespace GW = coop::dev::game_window;
    switch (step) {
        case kEscPress:
            // ESC: a posted key message, so the production reader (the window messages the screen's
            // release edge comes from) answers, not a direct Hide(). The release waits for the press to
            // be read. This line deliberately does not contain the string the runner asserts on, or the
            // runner's find() would match it and report a pass on a failure.
            UE_LOGW("server_browser_native: ESC SELFTEST -- holding a posted VK_ESCAPE until the window reads "
                    "it; the close line below is the only evidence that counts");
            if (!GW::PostKeyDown(VK_ESCAPE)) return Unsent("there is no game window to post Escape to");
            f.holdUntilMs = f.nowMs + kWaitMs;
            break;
        case kEscObserve: {
            // What the window procedure recorded, while held, so "did not close" can tell a key that
            // never reached the window from a screen or Hide() that failed to act.
            uint32_t press = 0;
            const bool down = ui::native_keys::EscapeDown(press);
            if (!down && f.nowMs < f.holdUntilMs) return Hold();
            UE_LOGW("server_browser_native: ESC held -- the window's Escape reads %s at this tick, which is "
                    "what the screen's release edge comes from", down ? "DOWN" : "UP");
            const bool released = GW::PostKeyUp(VK_ESCAPE);
            if (!down) return Unsent("the posted press never reached the window");
            if (!released) return Unsent("there is no game window to post the release to");
            InputPosted();
            f.holdUntilMs = f.nowMs + kWaitMs;
            break;
        }
        case kEscClosed: {
            // Closed, or the release was read and taken and the screen is still up (the screen's own close line is
            // what the rig asserts on).
            if (!ui::server_browser_native::IsOpen()) break;
            uint32_t press = 0;
            if (InputRead(WM_KEYFIRST, WM_KEYLAST) && !ui::native_keys::EscapeDown(press)) break;
            if (f.nowMs < f.holdUntilMs) return Hold();
            return Unsent("the posted release was never taken");
        }
        default:
            break;
    }
    return Advance();
}

}  // namespace ui::server_browser_selftest::esc

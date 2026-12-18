// ui/server_browser_selftest_esc.cpp -- see ui/server_browser_selftest_esc.h.

#include "ui/server_browser_selftest_esc.h"

#include "ui/native_keys.h"   // EscapeDown -- what the window's messages say of Escape

#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstdint>

namespace ui::server_browser_selftest::esc {

Move Run(int step) {
    switch (step) {
        case kEscPress:
            // ESC: synthesize a real key so the production reader (the window messages the screen's
            // release edge comes from) answers, not a direct Hide(). Press and hold across ticks. This
            // line deliberately does not contain the string the runner asserts on, or the runner's
            // find() would match it and report a pass on a failure.
            UE_LOGW("server_browser_native: ESC SELFTEST -- holding VK_ESCAPE for several ticks; "
                    "the close line below is the only evidence that counts");
            ::keybd_event(VK_ESCAPE, 0, 0, 0);
            break;
        case kEscObserve: {
            // Sample what the window procedure recorded, mid-hold, so "did not close" can tell a key
            // that never reached the window from a screen or Hide() that failed to act.
            uint32_t press = 0;
            UE_LOGW("server_browser_native: ESC held -- the window's Escape reads %s at this tick, which is "
                    "what the screen's release edge comes from",
                    ui::native_keys::EscapeDown(press) ? "DOWN" : "UP");
            break;
        }
        case kEscRelease:
            ::keybd_event(VK_ESCAPE, 0, KEYEVENTF_KEYUP, 0);
            break;
        default:
            break;
    }
    return Advance();
}

}  // namespace ui::server_browser_selftest::esc

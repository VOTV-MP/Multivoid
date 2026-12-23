// ui/server_browser_selftest_scrim.cpp -- see ui/server_browser_selftest_scrim.h.

#include "ui/server_browser_selftest_scrim.h"

#include "ui/server_browser_selftest_esc.h"   // esc::kEscPress -- where an unmeasured scrim hands over

#include "ue_wrap/core/log.h"

namespace ui::server_browser_selftest::scrim {
namespace {

int g_scrimOutside      = -1;  // -1 = not sampled, never a negative (an unrun phase is not a NO)
int g_scrimInsideWindow = -1;

// The posted pointer never got to the point: nothing is said about the scrim.
Move Unaimed() {
    UE_LOGE("server_browser_native: SCRIM SELFTEST INVALID -- the posted pointer never arrived, so whether a stray "
            "click is absorbed is UNMEASURED -- not passing.");
    return Jump(esc::kEscPress);
}

}  // namespace

Move Run(int step, const Frame& f) {
    switch (step) {
        // ---- the scrim ----
        case kScrimMoveOut:  // OUTSIDE the window: far left, over the menu's own button column.
            MovePointer(f.w / 12, f.h * 3 / 4);
            f.holdUntilMs = f.nowMs + kWaitMs;
            break;
        case kScrimSampleOut:
            if (!PointerAt(f.w / 12, f.h * 3 / 4)) return f.nowMs < f.holdUntilMs ? Hold() : Unaimed();
            g_scrimOutside = CursorInside(f.scrim);
            break;
        case kScrimMoveIn:  // INSIDE the window, where the list is.
            MovePointer(f.w / 2, f.h / 2);
            f.holdUntilMs = f.nowMs + kWaitMs;
            break;
        case kScrimSampleIn:
            if (!PointerAt(f.w / 2, f.h / 2)) return f.nowMs < f.holdUntilMs ? Hold() : Unaimed();
            g_scrimInsideWindow = CursorInside(f.scrim);
            if (g_scrimOutside == 1)
                UE_LOGW("server_browser_native: SCRIM SELFTEST PASS -- the scrim's rect holds the cursor "
                        "OUTSIDE the window (%d) so it spans the screen and absorbs a stray "
                        "click; inside-the-window reading %d (the window's own widgets sit "
                        "above it, so either value is consistent there).",
                        g_scrimOutside, g_scrimInsideWindow);
            else
                UE_LOGE("server_browser_native: SCRIM SELFTEST FAIL -- outside=%d inside=%d. The "
                        "scrim does NOT cover the screen, so a click that misses the window "
                        "reaches VOTV's own menu buttons underneath.",
                        g_scrimOutside, g_scrimInsideWindow);
            break;
        default:
            break;
    }
    return Advance();
}

}  // namespace ui::server_browser_selftest::scrim

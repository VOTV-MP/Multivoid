// ui/server_browser_selftest_pane.cpp -- see ui/server_browser_selftest_pane.h.

#include "ui/server_browser_selftest_pane.h"

#include "ui/server_browser_pane.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <cstdint>

namespace ui::server_browser_selftest::pane {
namespace {

namespace U  = ue_wrap::umg;
namespace SP = ui::server_browser_pane;

constexpr uint64_t kSettleMs    = 3000;   // how long the click may take to show before the verdict is FAIL
constexpr uint64_t kAimSettleMs = 200;    // the game reads a cursor move on its own tick: the press waits this long

bool Visible(void* w) {
    const auto v = U::WidgetVisibility(w);
    return v.has_value() && *v == 0;   // ESlateVisibility::Visible
}

}  // namespace

bool Red() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::browser_pane_red);
    return s;
}

Move Run(int step, const Frame& f) {
    const uint64_t nowMs = f.nowMs;
    uint64_t& holdUntilMs = f.holdUntilMs;
    switch (step) {
        case kFoldAim: {
            ue_wrap::FVector2D tl{}, sz{};
            void* h = SP::MoreInfoHeader();
            if (!h || !U::WidgetScreenRect(h, tl, sz) || sz.X < 1.f || sz.Y < 1.f) {
                UE_LOGE("server_browser_native: MORE INFO FAIL -- the More info header has no usable rect to click (%p %.0fx%.0f).",
                        h, sz.X, sz.Y);
                return Jump(kFoldAfter);
            }
            if (SP::Open() != SP::Section::Players) {
                UE_LOGE("server_browser_native: MORE INFO FAIL -- the pane did not start with Players open.");
                return Jump(kFoldAfter);
            }
            PlaceCursorOnAbsolute(tl.X + sz.X * 0.5f, tl.Y + sz.Y * 0.5f);
            holdUntilMs = nowMs + kAimSettleMs;
            break;
        }
        case kFoldDown:
            if (nowMs < holdUntilMs) return Hold();
            ::mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
            holdUntilMs = nowMs + kAimSettleMs;
            break;
        case kFoldUp:
            if (nowMs < holdUntilMs) return Hold();
            ::mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
            holdUntilMs = nowMs + kSettleMs;
            break;
        case kFoldVerify: {
            const bool folded = SP::Open() == SP::Section::MoreInfo && Visible(SP::MoreInfoBody()) && !Visible(SP::PlayersBody());
            if (!folded && nowMs < holdUntilMs) return Hold();
            if (folded)
                UE_LOGW("server_browser_native: MORE INFO PASS -- a click on the More info header opened that section and "
                        "folded Players.");
            else
                UE_LOGE("server_browser_native: MORE INFO FAIL -- after a click on the More info header the open section reads "
                        "%s, More info is %s and Players is %s (expected More info open, Visible, and Players hidden).",
                        SP::Open() == SP::Section::MoreInfo ? "More info" : "Players",
                        Visible(SP::MoreInfoBody()) ? "Visible" : "hidden", Visible(SP::PlayersBody()) ? "Visible" : "hidden");
            // A FAIL is said and the ladder goes on to the next family, as every red arm does.
            break;
        }
        default:
            break;
    }
    return Advance();
}

}  // namespace ui::server_browser_selftest::pane

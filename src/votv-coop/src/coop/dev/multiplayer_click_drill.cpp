// coop/dev/multiplayer_click_drill.cpp -- see coop/dev/multiplayer_click_drill.h.

#include "coop/dev/multiplayer_click_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/posted_click.h"
#include "coop/session/rig_verdict.h"
#include "ui/native_pointer.h"
#include "ui/server_browser_surface.h"
#include "ue_wrap/core/log.h"

namespace coop::dev::multiplayer_click_drill {
namespace {

namespace RV = coop::rig_verdict;
namespace PC = coop::dev::posted_click;

constexpr const char* kTag = "multiplayer-click";
// Each wait on the window procedure (the pointer reaching the button, the press and the release being read) is
// bounded: past it the drill is INVALID. The verdict FAIL is never a clock: it comes the tick after the release is read.
constexpr int kBoundTicks = 300;

enum class Step { Aim, Down, Held, Up, Released, Settle, Done };

Step    g_step = Step::Aim;
int     g_ticks = 0;   // ticks spent in the current step
PC::Aim g_aim;

bool Armed() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::multiplayer_click_drill);
    return s;
}

void Go(Step s) {
    g_step = s;
    g_ticks = 0;
}

// Says the verdict and gives the pointer back to the OS, whatever the verdict.
void Finish(RV::Outcome o, const char* what) {
    ui::native_pointer::Release();
    RV::Say(kTag, o, "%s", what);
    Go(Step::Done);
}

}  // namespace

bool BindOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::multiplayer_click_bind_off);
    return s;
}

void Tick(void* button) {
    if (!Armed() || g_step == Step::Done) return;

    switch (g_step) {
        case Step::Aim:
            if (ui::server_browser_surface::IsOpen()) {
                Finish(RV::Outcome::Invalid, "the browser was open before the click");
                return;
            }
            switch (PC::AimAtWidget(g_aim, button)) {
                case PC::Aimed::NoWindow:
                    Finish(RV::Outcome::Invalid, "the game window was not found to post to");
                    return;
                case PC::Aimed::Wait:
                    if (++g_ticks >= kBoundTicks) Finish(RV::Outcome::Invalid, "the pointer never reached the button");
                    return;
                case PC::Aimed::On:
                    UE_LOGI("[multiplayer_click_drill] the pointer is on the MULTIPLAYER button -- pressing");
                    Go(Step::Down);
                    return;
            }
            return;

        case Step::Down:
            if (!PC::PostDown(g_aim)) {
                Finish(RV::Outcome::Invalid, "the game window was not found to post to");
                return;
            }
            Go(Step::Held);
            return;

        case Step::Held:
            // The release edge is a button seen down on one tick and up on a later one: the up is posted a tick after
            // the press has been read.
            if (!ui::native_pointer::LeftDown()) {
                if (++g_ticks >= kBoundTicks) Finish(RV::Outcome::Invalid, "the posted press never read as down");
                return;
            }
            Go(Step::Up);
            return;

        case Step::Up:
            if (!PC::PostUp(g_aim)) {
                Finish(RV::Outcome::Invalid, "the game window was not found to post to");
                return;
            }
            Go(Step::Released);
            return;

        case Step::Released:
            if (ui::server_browser_surface::IsOpen()) {
                Finish(RV::Outcome::Pass, "the browser opened on the button's own click");
                return;
            }
            // The window procedure has processed the release once the held pointer reads it as up; Slate dispatches
            // the click inside that same message or the next tick, so the verdict waits exactly one more tick.
            if (ui::native_pointer::LeftDown()) {
                if (++g_ticks >= kBoundTicks) Finish(RV::Outcome::Invalid, "the posted release never read as up");
                return;
            }
            Go(Step::Settle);
            return;

        case Step::Settle:
            if (ui::server_browser_surface::IsOpen())
                Finish(RV::Outcome::Pass, "the browser opened on the button's own click");
            else
                Finish(RV::Outcome::Fail, "the button was clicked and the browser stayed closed");
            return;

        case Step::Done:
            return;
    }
}

}  // namespace coop::dev::multiplayer_click_drill

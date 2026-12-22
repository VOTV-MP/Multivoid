// coop/dev/multiplayer_click_drill.cpp -- see coop/dev/multiplayer_click_drill.h.

#include "coop/dev/multiplayer_click_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/posted_click.h"
#include "coop/session/rig_verdict.h"
#include "ui/native_pointer.h"
#include "ui/server_browser_actions.h"
#include "ui/server_browser_native.h"
#include "ui/multiplayer_menu.h"
#include "ui/server_browser_surface.h"
#include "ue_wrap/core/log.h"

#include <cstdio>
#include <cstring>
#include <string>

namespace coop::dev::multiplayer_click_drill {
namespace {

namespace RV = coop::rig_verdict;
namespace PC = coop::dev::posted_click;

constexpr const char* kTag = "multiplayer-click";
// Each wait on the window procedure (the pointer reaching the button, the press and the release being read) is
// bounded: past it the drill is INVALID. The verdict FAIL is never a clock: it comes when the click has been handled.
constexpr int kBoundTicks = 300;

enum class Arm { Off, Open, Actions };

Arm WhichArm() {
    static const Arm a = [] {
        const std::string s = coop::config::ResolveEnum(::coop::config_registry::rows::multiplayer_click_drill);
        return s == "open" ? Arm::Open : s == "actions" ? Arm::Actions : Arm::Off;
    }();
    return a;
}

// What is pressed, in order: the Join a game button, then (arm `actions`) the browser's Update list and its Back.
enum class Target { Multiplayer, Refresh, Back };
enum class Step { Aim, Down, Up, Released, Done };

Target  g_target = Target::Multiplayer;
Step    g_step = Step::Aim;
int     g_ticks = 0;   // ticks spent in the current step
PC::Aim g_aim;

void Go(Step s) {
    g_step = s;
    g_ticks = 0;
}

void* WidgetOf(Target t, void* multiplayerButton) {
    switch (t) {
        case Target::Multiplayer: return multiplayerButton;
        case Target::Refresh:     return ui::server_browser_actions::RefreshButton();
        case Target::Back:        return ui::server_browser_native::BackButton();
    }
    return nullptr;
}

const char* NameOf(Target t) {
    switch (t) {
        case Target::Multiplayer: return "the Join a game button";
        case Target::Refresh:     return "Update list";
        case Target::Back:        return "Back";
    }
    return "";
}

// The state the click was to set. Update list's is the outcome its handler records (a fetch the browser's own timer asks for
// records none); Back's is the browser closing.
bool Effect(Target t) {
    switch (t) {
        case Target::Multiplayer: return ui::server_browser_surface::IsOpen();
        case Target::Refresh:     return std::strcmp(ui::server_browser_actions::LastOutcome(), "refresh") == 0;
        case Target::Back:        return !ui::server_browser_surface::IsOpen();
    }
    return false;
}

const char* Missing(Target t) {
    switch (t) {
        case Target::Multiplayer: return "the button was clicked and the browser stayed closed";
        case Target::Refresh:     return "a click on Update list was handled and no refresh of the list was asked for";
        case Target::Back:        return "a click on Back was handled and the browser stayed open";
    }
    return "";
}

// Says the verdict and gives the pointer back to the OS, whatever the verdict.
void Finish(RV::Outcome o, const char* what) {
    ui::native_pointer::Release();
    RV::Say(kTag, o, "%s", what);
    Go(Step::Done);
}

void FinishOn(RV::Outcome o, const char* fmt, Target t) {
    char what[160];
    std::snprintf(what, sizeof(what), fmt, NameOf(t));
    Finish(o, what);
}

// The click took its effect: the next target, or the verdict when it was the last.
void Took() {
    if (g_target == Target::Multiplayer && WhichArm() == Arm::Open) {
        Finish(RV::Outcome::Pass, "the browser opened on the button's own click");
        return;
    }
    if (g_target == Target::Back) {
        Finish(RV::Outcome::Pass, "the browser opened on the click, Update list asked for a new list and Back closed the browser");
        return;
    }
    g_target = g_target == Target::Multiplayer ? Target::Refresh : Target::Back;
    PC::Forget(g_aim);
    Go(Step::Aim);
}

}  // namespace

bool BindOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::multiplayer_click_bind_off);
    return s;
}

bool ActionsBindOff() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::browser_actions_bind_off);
    return s;
}

void Tick(void* button) {
    if (WhichArm() == Arm::Off || g_step == Step::Done) return;

    switch (g_step) {
        case Step::Aim: {
            // The first click needs the browser closed, every later one needs it open.
            const bool open = ui::server_browser_surface::IsOpen();
            if (g_target == Target::Multiplayer && coop::multiplayer_menu::IsLineHidden()) {
                Finish(RV::Outcome::Invalid, "multiplayer_menu_off is on: there is no Join a game button to click");
                return;
            }
            if (g_target == Target::Multiplayer && open) {
                Finish(RV::Outcome::Invalid, "the browser was open before the click");
                return;
            }
            if (g_target != Target::Multiplayer && !open) {
                FinishOn(RV::Outcome::Invalid, "the browser closed before the click on %s", g_target);
                return;
            }
            switch (PC::AimAtWidget(g_aim, WidgetOf(g_target, button))) {
                case PC::Aimed::NoWindow:
                    Finish(RV::Outcome::Invalid, "the game window was not found to post to");
                    return;
                case PC::Aimed::Covered:
                    Finish(RV::Outcome::Invalid, PC::kCoveredText);
                    return;
                case PC::Aimed::Wait:
                    if (++g_ticks >= kBoundTicks) FinishOn(RV::Outcome::Invalid, "the pointer never reached %s", g_target);
                    return;
                case PC::Aimed::On:
                    UE_LOGI("[multiplayer_click_drill] the pointer is on %s -- pressing", NameOf(g_target));
                    Go(Step::Down);
                    return;
            }
            return;
        }

        case Step::Down:
            switch (PC::PostDown(g_aim, WidgetOf(g_target, button))) {
                case PC::Pressed::Sent:     break;
                case PC::Pressed::Moved:    Go(Step::Aim); return;
                case PC::Pressed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
            }
            // The release waits until the button reads pressed.
            Go(Step::Up);
            return;

        case Step::Up:
            switch (PC::AwaitPress(g_aim, WidgetOf(g_target, button), NameOf(g_target))) {
                case PC::Landing::Wait:   return;
                case PC::Landing::Lost:   Go(Step::Aim); return;
                case PC::Landing::GaveUp: Finish(RV::Outcome::Invalid, PC::kNeverPressedText); return;
                case PC::Landing::Landed: break;
            }
            if (!PC::PostUp(g_aim)) {
                Finish(RV::Outcome::Invalid, "the game window was not found to post to");
                return;
            }
            Go(Step::Released);
            return;

        case Step::Released:
            // Slate dispatches the click inside the message that carries the release: the effect is judged first, and the
            // verdict FAIL is said the moment that message has been handled and the effect is missing.
            if (Effect(g_target)) {
                Took();
                return;
            }
            if (PC::ClickHandled(g_aim)) {
                const char* const lost = PC::LostClick();
                Finish(lost ? RV::Outcome::Invalid : RV::Outcome::Fail, lost ? lost : Missing(g_target));
                return;
            }
            if (++g_ticks >= kBoundTicks) FinishOn(RV::Outcome::Invalid, "the posted release on %s was never handled", g_target);
            return;

        case Step::Done:
            return;
    }
}

}  // namespace coop::dev::multiplayer_click_drill

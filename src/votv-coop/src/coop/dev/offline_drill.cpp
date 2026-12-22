// coop/dev/offline_drill.cpp -- see coop/dev/offline_drill.h.

#include "coop/dev/offline_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_cursor.h"
#include "coop/dev/posted_click.h"
#include "coop/net/end_reason.h"
#include "coop/net/master_slots.h"
#include "coop/net/online_services.h"
#include "coop/net/session.h"
#include "coop/net/session_config.h"
#include "coop/session/join_progress.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/session_manager.h"
#include "harness/session_runtime.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_pointer.h"
#include "ui/server_browser_actions.h"
#include "ui/server_browser_native.h"
#include "ui/server_browser_panels.h"
#include "ui/server_browser_surface.h"
#include "ui/server_browser_tabs.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace coop::dev::offline_drill {
namespace {

namespace RV     = coop::rig_verdict;
namespace PC     = coop::dev::posted_click;
namespace slots  = coop::net::master_slots;
namespace online = coop::net::online_services;
namespace jp     = coop::join_progress;
namespace sm     = coop::session_manager;
namespace tabs   = ui::server_browser_tabs;

constexpr const char* kTag = "offline";
// Every browser step is bounded by this, counted from the step's own start: a step that waits on something that never comes ends
// INVALID and names it. The join waits on a second process (the host's world), which takes a run's worth of minutes.
constexpr uint64_t kBoundMs     = 90000;
constexpr uint64_t kJoinBoundMs = 300000;

bool Armed() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::offline_drill);
    return s;
}

enum class Target { TabCustom, TabPublic, Refresh, Back };
enum class Step { WaitReady, WaitShown, Aim, Down, Up, Released, WaitNotice, Queue, WaitRefusal, WaitJoined, Done };

const char* StepWaits(Step s) {
    switch (s) {
    case Step::WaitReady:   return "the Join a game button to be injected";
    case Step::WaitShown:   return "the browser to show";
    case Step::Aim:         return "the posted pointer to be on the control";
    case Step::Down:        return "the button-down message to be posted";
    case Step::Up:          return "the press to register on the control";
    case Step::Released:    return "the click to take its effect";
    case Step::WaitNotice:  return "the list to show the online-services-off notice";
    case Step::Queue:       return "the latched join to be queued";
    case Step::WaitRefusal: return "the join's refusal and the browser's notice";
    case Step::WaitJoined:  return "rig: READY joined";
    case Step::Done:        return "nothing";
    }
    return "?";
}

const char* NameOf(Target t) {
    switch (t) {
    case Target::TabCustom: return "the Custom tab";
    case Target::TabPublic: return "the Public tab";
    case Target::Refresh:   return "Update list";
    case Target::Back:      return "Back";
    }
    return "";
}

// Game thread only: Tick and OnMilestone both run there.
Step     g_step = Step::WaitReady;
uint64_t g_stepMs = 0;               // when the current step began
Target   g_target = Target::TabCustom;
PC::Aim  g_aim;

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

// Says the verdict and gives the pointer back to the OS, whatever the verdict.
void Finish(RV::Outcome o, const char* what) {
    ui::native_pointer::Release();
    RV::Say(kTag, o, "%s", what);
    Go(Step::Done);
}

void* WidgetOf(Target t) {
    switch (t) {
    case Target::TabCustom: return tabs::Tab(slots::kCustomIndex);
    case Target::TabPublic: return tabs::Tab(slots::kOfficialIndex);
    case Target::Refresh:   return ui::server_browser_actions::RefreshButton();
    case Target::Back:      return ui::server_browser_native::BackButton();
    }
    return nullptr;
}

// The state the click was to set. Update list's is the outcome its handler records; Back's is the browser closing.
bool Effect(Target t) {
    switch (t) {
    case Target::TabCustom: return slots::SelectedIndex() == slots::kCustomIndex;
    case Target::TabPublic: return slots::SelectedIndex() == slots::kOfficialIndex;
    case Target::Refresh:   return std::strcmp(ui::server_browser_actions::LastOutcome(), "refresh") == 0;
    case Target::Back:      return !ui::server_browser_surface::IsOpen();
    }
    return false;
}

// The red ending: the Public tab is the chosen one and its slot is not off.
bool PublicIsOff() {
    if (slots::SelectedIndex() != slots::kOfficialIndex) return true;
    if (slots::Reason(slots::kOfficialIndex) == slots::OffReason::OnlineServicesOff) return true;
    Finish(RV::Outcome::Fail, "Public is not off: the Public tab is chosen and online services are on");
    return false;
}

void ReadyTick(void* menu) {
    // The button is part of the way a player opens the browser, so it must exist before the browser opens.
    if (!coop::multiplayer_menu::IsInjectedInto(menu)) return;
    coop::dev::drill_cursor::EnsureInstalled();
    if (!coop::dev::drill_cursor::Installed()) {
        Finish(RV::Outcome::Invalid, "the drill cursor is not installed: run with drill_cursor=1");
        return;
    }
    if (coop::config::ResolveString(::coop::config_registry::rows::offline_drill_addr).empty()) {
        Finish(RV::Outcome::Invalid, "offline_drill_addr is empty: the last step has no host to dial");
        return;
    }
    UE_LOGI("offline: opening the browser the way the Join a game button does");
    ui::server_browser_surface::Open();
    Go(Step::WaitShown);
}

// One click's effect was seen: the next control, the next wait, or the next stage.
void Took() {
    PC::Forget(g_aim);
    switch (g_target) {
    case Target::TabCustom:
        g_target = Target::TabPublic;
        Go(Step::Aim);
        return;
    case Target::TabPublic:
        if (!PublicIsOff()) return;
        Go(Step::WaitNotice);
        return;
    case Target::Refresh:
        UE_LOGI("offline: refresh clicked");
        g_target = Target::Back;
        Go(Step::Aim);
        return;
    case Target::Back:
        ui::native_pointer::Release();
        Go(Step::Queue);
        return;
    }
}

const char* Missing(Target t) {
    switch (t) {
    case Target::TabCustom: return "a click on the Custom tab was handled and the tab was not chosen";
    case Target::TabPublic: return "a click on the Public tab was handled and the tab was not chosen";
    case Target::Refresh:   return "a click on Update list was handled and no refresh of the list was asked for";
    case Target::Back:      return "a click on Back was handled and the browser stayed open";
    }
    return "";
}

// The three steps that need a control: aim at it, press it, and judge the click. The pointer is posted window messages, as a
// player's is, so the screens' own hit tests decide.
void ClickTick(bool shown) {
    void* const w = WidgetOf(g_target);
    switch (g_step) {
    case Step::Aim:
        if (!shown || !w) {
            Finish(RV::Outcome::Invalid, (std::string("the browser is not showing ") + NameOf(g_target)).c_str());
            return;
        }
        // A tab already chosen needs no click: the transition the notice waits on is the other tab's.
        if ((g_target == Target::TabCustom || g_target == Target::TabPublic) && Effect(g_target)) {
            Took();
            return;
        }
        switch (PC::AimAtWidget(g_aim, w)) {
        case PC::Aimed::Wait:     return;
        case PC::Aimed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        case PC::Aimed::Covered:  Finish(RV::Outcome::Invalid, PC::kCoveredText); return;
        case PC::Aimed::On:       Go(Step::Down); return;
        }
        return;

    case Step::Down:
        switch (PC::PostDown(g_aim, w)) {
        case PC::Pressed::Sent:     break;
        case PC::Pressed::Moved:    Go(Step::Aim); return;
        case PC::Pressed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        }
        Go(Step::Up);  // the release is posted once the button reads pressed
        return;

    case Step::Up:
        switch (PC::AwaitPress(g_aim, w, NameOf(g_target))) {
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
        // Slate completes the click inside the message that carries the release: the effect is judged first, and FAIL is said the
        // moment that message has been handled and the effect is missing.
        if (Effect(g_target)) {
            Took();
            return;
        }
        if (PC::ClickHandled(g_aim)) {
            const char* const lost = PC::LostClick();
            Finish(lost ? RV::Outcome::Invalid : RV::Outcome::Fail, lost ? lost : Missing(g_target));
        }
        return;

    default:
        return;
    }
}

// The join a menu client queues that needs our relay: a P2P client of the Public slot, with the latch set.
coop::net::Config LatchedJoin() {
    coop::net::Config cfg;
    cfg.role = coop::net::Role::Client;
    cfg.topology = coop::net::Topology::P2P;
    cfg.signalingUrl = "127.0.0.1:1";
    cfg.signalingToken = "x";
    cfg.signalingOrigin = online::Origin::Public;
    cfg.usesOnlineServices = true;
    return cfg;
}

void RefusalTick(bool shown) {
    jp::Notice n;
    const bool have = jp::PeekNotice(n);
    if (have && n.code != coop::net::EndReason::OnlineServicesOff) {
        char what[200];
        std::snprintf(what, sizeof(what), "the latched join was refused under [%s], not MV-J34",
                      coop::net::Describe(n.code).id);
        Finish(RV::Outcome::Fail, what);
        return;
    }
    if (harness::session_runtime::Session().running()) {
        Finish(RV::Outcome::Fail, "the latched join started a session while online services are off");
        return;
    }
    // Both events: the refusal, and the browser the refused join opened showing its notice again.
    if (!have || !shown || !ui::server_browser_panels::ServicesOffNoticeShown()) return;
    UE_LOGI("offline: MV-J34 refusal seen and the notice shown again");
    jp::ClearNotice();   // the dialog's OK button does the same, so nothing blocks the dial below
    coop::net::Refusal why;
    if (!sm::ConnectDirect(coop::config::ResolveString(::coop::config_registry::rows::offline_drill_addr), &why)) {
        Finish(RV::Outcome::Invalid, "the dial by address was not accepted (a busy action, a bad address, or a refused substrate)");
        return;
    }
    Go(Step::WaitJoined);
}

}  // namespace

void OnMenuGone() {
    // Before the hold nothing leaks, and the run waits on its own bound; held, no tick will come to give it back.
    if (!Armed() || g_step == Step::Done || !ui::native_pointer::Held()) return;
    Finish(RV::Outcome::Invalid, (std::string("the menu was destroyed while waiting for ") + StepWaits(g_step)).c_str());
}

void OnMilestone(const char* milestone) {
    if (!Armed() || g_step != Step::WaitJoined || !milestone || std::strcmp(milestone, "joined") != 0) return;
    if (online::LeakCount() > 0) {
        Finish(RV::Outcome::Fail, "online: LEAK was said");
        return;
    }
    Finish(RV::Outcome::Pass, "steps 1-4: notice, refresh, MV-J34 refusal, joined by address");
}

void Tick(void* menu, bool shown) {
    if (!Armed() || g_step == Step::Done || !menu) return;
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();

    // A contact the backstop caught is a defect the moment it is said.
    if (online::LeakCount() > 0) {
        Finish(RV::Outcome::Fail, "online: LEAK was said: a caller reached our servers while online services are off");
        return;
    }
    const uint64_t bound = g_step == Step::WaitJoined ? kJoinBoundMs : kBoundMs;
    if (::GetTickCount64() - g_stepMs > bound) {
        char what[160];
        std::snprintf(what, sizeof(what), "timed out waiting for %s (step %d)", StepWaits(g_step), static_cast<int>(g_step));
        Finish(RV::Outcome::Invalid, what);
        return;
    }

    switch (g_step) {
    case Step::WaitReady:
        ReadyTick(menu);
        return;

    case Step::WaitShown:
        if (!shown) return;
        // Opened on Public with the switch on: nothing more to learn.
        if (!PublicIsOff()) return;
        g_target = Target::TabCustom;
        Go(Step::Aim);
        return;

    case Step::Aim:
    case Step::Down:
    case Step::Up:
    case Step::Released:
        ClickTick(shown);
        return;

    case Step::WaitNotice:
        // The notice is said on the transition to Public, from the panel's own paint.
        if (!ui::server_browser_panels::ServicesOffNoticeShown()) return;
        UE_LOGI("offline: the Public tab shows the online-services-off notice");
        g_target = Target::Refresh;
        Go(Step::Aim);
        return;

    case Step::Queue:
        if (!sm::QueueDrillStart(LatchedJoin())) {
            Finish(RV::Outcome::Invalid, "the drill's join was not queued (a busy action, or the dev switch is off)");
            return;
        }
        Go(Step::WaitRefusal);
        return;

    case Step::WaitRefusal:
        RefusalTick(shown);
        return;

    case Step::WaitJoined: {
        // A failed dial leaves the menu standing with the end-reason notice up; a join that goes on loads the host's world, and the
        // milestone says the rest.
        jp::Notice n;
        if (jp::PeekNotice(n)) {
            char what[200];
            std::snprintf(what, sizeof(what), "the dial by address failed under [%s]", coop::net::Describe(n.code).id);
            Finish(RV::Outcome::Fail, what);
        }
        return;
    }

    case Step::Done:
        return;
    }
}

}  // namespace coop::dev::offline_drill

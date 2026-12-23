// coop/dev/host_tools_drill.cpp -- see coop/dev/host_tools_drill.h. The scripts of the two roles, what the two peers do to
// each other, the waits and the verdict; the checks of the window itself are in host_tools_drill_items.cpp, _tabs.cpp and
// _myself.cpp.

#include "coop/dev/host_tools_drill.h"

#include "coop/cheats/cheat_request.h"
#include "coop/commands/command_sync.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/host_tools_drill_input.h"
#include "host_tools_drill_shared.h"
#include "coop/permissions/grants_core.h"
#include "coop/player/players_registry.h"
#include "coop/session/local_grants.h"
#include "coop/session/rig_ready.h"
#include "ui/cheat_event_binds.h"
#include "ui/host_tools/host_tools_window.h"
#include "ui/host_tools/spawn_menu_tools.h"
#include "ui/native_surface.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/ui_menu.h"

#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <string>

namespace coop::dev::host_tools_drill {

State g;

namespace {

namespace CF = coop::config;
namespace CH = coop::cheats;
namespace CP = ui::cheat_panes;
namespace CR = ::coop::config_registry;
namespace DC = coop::dev::drill_chat;
namespace G  = coop::permissions::grants;
namespace Hands = coop::dev::host_tools_drill::input;
namespace LG = coop::session::local_grants;
namespace RV = coop::rig_verdict;
namespace SF = ui::native_surface;
namespace SMT = ui::host_tools::spawn_menu_tools;
namespace W  = ui::host_tools::window;

constexpr const char* kTag = "host-tools";
// The lines the two peers sequence themselves on, with kGuestReady and kSpawned.
constexpr const char* kOnItems = "[HTD] guest on items";
constexpr const char* kHeld = "[HTD] guest held";
constexpr const char* kFailed = "[HTD] failed";
// Time bounds, each INVALID: a step of this peer's own screen, and one that waits on the other player.
constexpr uint64_t kStepBoundMs = 60000;
constexpr uint64_t kPeerBoundMs = 300000;

// The host's script and the guest's.
constexpr Step kHostScript[] = {
    Step::Ready, Step::Open, Step::TabsAtOpen, Step::Listed, Step::SearchFocus, Step::Narrowed, Step::Restored,
    Step::SearchEscape, Step::SearchLeft, Step::PickRow, Step::Picked, Step::CountFocus, Step::CountLetter, Step::CountDigit,
    Step::CountOver, Step::CountLeave, Step::CountHeld, Step::CountOne, Step::CountEscape, Step::CountLeft, Step::SpawnReady,
    Step::Spawn, Step::Spawned, Step::MenuOffered, Step::MenuClick, Step::MenuFollowed, Step::MenuBack, Step::MenuRestored,
    Step::TargetStep, Step::TargetSet, Step::DoubleClick, Step::DoubleSpawned,
    Step::PressEvents, Step::DrawnEvents, Step::EventsListed, Step::EventPick, Step::EventPicked, Step::EventRun,
    Step::EventRan, Step::AskPick, Step::AskPicked, Step::AskRun, Step::AskShown, Step::AskBack, Step::AskGone,
    Step::PressCreatures, Step::DrawnCreatures, Step::CreaturePick, Step::CreaturePicked, Step::CreatureSpawn,
    Step::CreatureSpawned, Step::PressWorld, Step::DrawnWorld, Step::PointsAdd, Step::PointsAdded, Step::PointsTake,
    Step::PointsTaken, Step::PressMyself, Step::DrawnMyselfTab, Step::Unstuck, Step::UnstuckLanded, Step::Hurt,
    Step::HealPress, Step::Healed, Step::CatchBegin, Step::CatchEscape, Step::CatchKept, Step::CatchAgain, Step::Bound,
    Step::Grant, Step::AwaitSpawned, Step::Revoke, Step::AwaitHeld, Step::Escape, Step::Closed, Step::Reopen,
    Step::PressClose, Step::ClosedAgain,
};
constexpr Step kGuestScript[] = {
    Step::Ready, Step::WalkAway, Step::Open, Step::TabsAtOpen, Step::DrawnMyself, Step::WaitGrant, Step::Followed,
    Step::Teleport, Step::Teleported, Step::PressEvents, Step::DrawnEvents, Step::EventsListed, Step::PressWorld,
    Step::DrawnWorld, Step::PressItems, Step::Listed, Step::SearchFocus, Step::Narrowed, Step::PickRow, Step::Picked,
    Step::CountFocus, Step::CountLetter, Step::CountDigit, Step::CountOver, Step::CountLeave, Step::CountHeld,
    Step::CountOne, Step::SpawnReady, Step::Spawn, Step::Spawned, Step::OnItems, Step::AwaitRevoke, Step::FollowedGone,
    Step::Escape, Step::Closed, Step::Reopen, Step::PressClose, Step::ClosedAgain,
};

enum Role { kNone, kHost, kGuest };

std::atomic<int> g_role{kNone};
int              g_at = 0;             // the step of the role's script
uint64_t         g_stepMs = 0;
bool             g_done = false;
bool             g_granted = false;    // the host set net.allow_player_cheats and has to reset it
int              g_heldBefore = 0;

bool Armed() {
    static const bool s = CF::ResolveEnum(CR::rows::host_tools_drill) != "off";
    return s;
}

bool NoFollowRed() {
    static const bool s = CF::ResolveEnum(CR::rows::host_tools_drill_red) == "no_follow";
    return s;
}

Step Now() {
    if (g_done) return Step::Done;
    return IsHost() ? kHostScript[g_at] : kGuestScript[g_at];
}

void GiveBack() {
    if (g_granted) coop::command_sync::Submit("reset net.allow_player_cheats");
    g_granted = false;
    if (g.bound) CP::ClearEventBind(kEvent);
    g.bound = false;
    if (g.menuFlipped) SMT::SetSwitch(g.menuWas);
    g.menuFlipped = false;
    if (g.pointsAdded) CH::AddPoints(-kPoints);
    g.pointsAdded = false;
    if (g.walk && g.walk->state.load() == 0) coop::director::CancelBackgroundWalk(*g.walk);
    CP::CancelEventBindCaptureOf(CP::CaptureOwner::Window);
    W::DevNoFollow(false);
}

void End() {
    g_done = true;
    GiveBack();
    Hands::Release();
}

void OpenStep() {
    g_heldBefore = SF::ModalCount();
    W::Open();
    if (!W::IsOpen()) {
        Finish(RV::Outcome::Fail, "Open() in a loaded world opened no window");
        return;
    }
    Next();
}

// The host starts once the guest stands away from it; the guest says so at the end of its walk.
void Ready() {
    if (IsHost() && !DC::SeenHas(kGuestReady)) return;
    if (!coop::players::Registry::Get().Local() || !ue_wrap::ui_menu::GamemodeMenu() || SF::CoverStands() || SF::ModalShown())
        return;
    if (!IsHost() && LG::Has(G::Projected::Cheats)) {
        Finish(RV::Outcome::Invalid, "the guest starts with the cheats right; the drill starts without it (not Sandbox)");
        return;
    }
    Next();
}

void TabsAtOpen() {
    const std::string wanted = IsHost() ? "Items Events Creatures World Myself" : "Myself";
    const std::string first = IsHost() ? "Items" : "Myself";
    if (!Await(Strip() == wanted && CurrentTab() == first, "the window shows the tabs '%s' (open: %s), not '%s' (open: %s)",
               Strip().c_str(), CurrentTab().c_str(), wanted.c_str(), first.c_str()))
        return;
    Next();
}

// The open window after the right arrives: the guest's tabs join and the open one stays.
void Followed() {
    if (!Await(Strip() == "Items Events World Myself" && CurrentTab() == "Myself",
               "the right to cheat arrived and the window shows the tabs '%s' (open: %s)", Strip().c_str(),
               CurrentTab().c_str()))
        return;
    Next();
}

// The open window after the right goes: the tabs of the right leave and Myself takes the open one's place.
void FollowedGone() {
    if (!Await(Strip() == "Myself" && CurrentTab() == "Myself",
               "the right to cheat went and the window still shows the tabs '%s' (open: %s)", Strip().c_str(),
               CurrentTab().c_str()))
        return;
    Next();
}

// The window is gone and nothing of it is left pinned.
bool ClosedHolds() {
    return Await(!W::IsOpen(), "the window was told to close and is still open") &&
           Await(SF::ModalCount() == g_heldBefore, "%d windows are held after the close, %d before the open", SF::ModalCount(),
                 g_heldBefore);
}

// The last step of a script: the host's PASS, after the guest said that it held.
void ClosedAgain() {
    if (!ClosedHolds()) return;
    End();
    if (IsHost()) {
        RV::Say(kTag, RV::Outcome::Pass, "host and guest: all tabs, both boxes left by Escape, Spawn and a double click at "
                                         "the guest, the Sandbox switch, an event, a creature, the points, Unstuck, Restore, "
                                         "Teleport, the key catch, the right followed while open, both closes");
    } else {
        DC::Say(kHeld);
        UE_LOGI("host_tools_drill: guest: held");
    }
}

// What one peer does that the other has to see.
void PeerSteps(Step step) {
    switch (step) {
    case Step::Grant:
        g.world = Count(kItemClass);
        g_granted = true;
        coop::command_sync::Submit("set net.allow_player_cheats yes");
        Next();
        return;
    case Step::AwaitSpawned:
        if (!DC::SeenHas(kSpawned)) return;
        // The guest was answered Ok, so the host ran it: the item stands here.
        if (!AwaitSlow(Count(kItemClass) == g.world + 1, "the guest's spawn was answered and %d of the item stand, not %d",
                       Count(kItemClass), g.world + 1))
            return;
        UE_LOGI("host_tools_drill: host: the guest's %s stands in the host's world", kItem);
        Next();
        return;
    case Step::Revoke:
        if (!DC::SeenHas(kOnItems)) return;
        coop::command_sync::Submit("reset net.allow_player_cheats");
        g_granted = false;
        Next();
        return;
    case Step::AwaitHeld:
        if (DC::SeenHas(kHeld)) Next();
        return;
    case Step::WaitGrant:
        if (LG::Has(G::Projected::Cheats)) Next();
        return;
    case Step::OnItems:
        W::DevNoFollow(NoFollowRed());   // the red: from here the window does not follow a change of right
        DC::Say(kOnItems);
        Next();
        return;
    case Step::AwaitRevoke:
        if (!LG::Has(G::Projected::Cheats)) Next();
        return;
    default:
        return;
    }
}

// The window has to stand through every step that looks at it; the closing steps, the Escapes and the key catch judge it
// themselves.
bool ExpectsWindow(Step step) {
    switch (step) {
    case Step::Ready:
    case Step::WalkAway:
    case Step::Open:
    case Step::SearchLeft:
    case Step::CountLeft:
    case Step::CatchEscape:
    case Step::CatchKept:
    case Step::Closed:
    case Step::Reopen:
    case Step::PressClose:
    case Step::ClosedAgain: return false;
    default: return true;
    }
}

void Run() {
    const Step step = Now();
    if (ExpectsWindow(step) && !W::IsOpen()) {
        Finish(RV::Outcome::Fail, "the window closed by itself at step %d", static_cast<int>(step));
        return;
    }
    switch (step) {
    case Step::Ready: Ready(); return;
    case Step::Open: OpenStep(); return;
    case Step::TabsAtOpen: TabsAtOpen(); return;
    case Step::Followed: Followed(); return;
    case Step::FollowedGone: FollowedGone(); return;
    case Step::Escape:
        Posted(Hands::Key(VK_ESCAPE));
        Next();
        return;
    case Step::Closed:
        if (ClosedHolds()) Next();
        return;
    case Step::Reopen:
        W::Open();
        if (!Await(W::IsOpen(), "Open() after a close opened no window")) return;
        Next();
        return;
    case Step::PressClose:
        if (Press(W::DevCloseButton(), "the Close button")) Next();
        return;
    case Step::ClosedAgain: ClosedAgain(); return;
    case Step::WaitGrant:
    case Step::Grant:
    case Step::AwaitSpawned:
    case Step::Revoke:
    case Step::AwaitHeld:
    case Step::OnItems:
    case Step::AwaitRevoke: PeerSteps(step); return;
    case Step::WalkAway:
    case Step::DrawnMyself:
    case Step::Teleport:
    case Step::Teleported:
    case Step::PressMyself:
    case Step::DrawnMyselfTab:
    case Step::Unstuck:
    case Step::UnstuckLanded:
    case Step::Hurt:
    case Step::HealPress:
    case Step::Healed:
    case Step::CatchBegin:
    case Step::CatchEscape:
    case Step::CatchKept:
    case Step::CatchAgain:
    case Step::Bound: MyselfStep(step); return;
    case Step::PressEvents:
    case Step::DrawnEvents:
    case Step::EventsListed:
    case Step::EventPick:
    case Step::EventPicked:
    case Step::EventRun:
    case Step::EventRan:
    case Step::AskPick:
    case Step::AskPicked:
    case Step::AskRun:
    case Step::AskShown:
    case Step::AskBack:
    case Step::AskGone:
    case Step::PressCreatures:
    case Step::DrawnCreatures:
    case Step::CreaturePick:
    case Step::CreaturePicked:
    case Step::CreatureSpawn:
    case Step::CreatureSpawned:
    case Step::PressWorld:
    case Step::DrawnWorld:
    case Step::PointsAdd:
    case Step::PointsAdded:
    case Step::PointsTake:
    case Step::PointsTaken: TabsStep(step); return;
    case Step::Done: return;
    default: ItemsStep(step); return;
    }
}

bool WaitsOnPeer(Step s) {
    return s == Step::Ready || s == Step::WaitGrant || s == Step::AwaitSpawned || s == Step::Revoke || s == Step::AwaitHeld ||
           s == Step::AwaitRevoke;
}

void OnStatusChanged() { ++g.statusEvents; }

// Any thread.
void OnMilestone(const char* milestone) {
    const std::string m(milestone);
    if (m == "hosting") g_role.store(kHost, std::memory_order_release);
    else if (m == "joined") g_role.store(kGuest, std::memory_order_release);
}

// The wait behind Await and AwaitSlow.
bool AwaitFor(int ticks, bool holds, const char* fmt, va_list args) {
    if (holds) return true;
    if (Hands::Pending() || ++g.ticks <= ticks) return false;
    char what[300];
    std::vsnprintf(what, sizeof(what), fmt, args);
    Finish(RV::Outcome::Fail, "%s", what);
    return false;
}

}  // namespace

bool IsHost() { return g_role.load(std::memory_order_acquire) == kHost; }
const char* RoleName() { return IsHost() ? "host" : "guest"; }

void Finish(RV::Outcome o, const char* fmt, ...) {
    if (g_done) return;
    char what[360];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(what, sizeof(what), fmt, args);
    va_end(args);
    End();
    RV::Say(kTag, o, "%s: %s", RoleName(), what);
    DC::Say(kFailed);
}

void Next() {
    if (g_done) return;   // a verdict said during the step ends the script
    ++g_at;
    g_stepMs = ::GetTickCount64();
    g.ticks = g.drawn = g.sub = 0;
    Hands::Forget();
}

bool Await(bool holds, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    const bool ok = AwaitFor(kFollowTicks, holds, fmt, args);
    va_end(args);
    return ok;
}

bool AwaitSlow(bool holds, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    const bool ok = AwaitFor(kSlowTicks, holds, fmt, args);
    va_end(args);
    return ok;
}

bool Press(void* widget, const char* what) {
    const char* invalid = nullptr;
    const bool done = Hands::Press(widget, what, invalid);
    if (invalid) Finish(RV::Outcome::Invalid, "%s: %s", what, invalid);
    return done;
}

void Posted(bool ok) {
    if (!ok) Finish(RV::Outcome::Invalid, "the game window was not found to post to");
}

void Install() {
    if (Armed()) coop::rig_ready::milestones.Add(&OnMilestone);
}

void OnFrameTail() {
    if (!Armed() || g_done || g_role.load(std::memory_order_acquire) == kNone) return;
    if (g_stepMs == 0) {
        g_stepMs = ::GetTickCount64();
        DC::SeenHas(kFailed);   // the first Seen read starts the history of the other peer's lines
        CH::statusChanged.Add(&OnStatusChanged);
    }
    if (DC::SeenHas(kFailed)) {
        End();
        UE_LOGI("host_tools_drill: the other peer failed, so no later step runs");
        return;
    }
    if (::GetTickCount64() - g_stepMs > (WaitsOnPeer(Now()) ? kPeerBoundMs : kStepBoundMs)) {
        Finish(RV::Outcome::Invalid, "timed out at step %d", static_cast<int>(Now()));
        return;
    }
    Run();
}

}  // namespace coop::dev::host_tools_drill

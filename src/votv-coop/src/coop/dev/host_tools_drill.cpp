// coop/dev/host_tools_drill.cpp -- see coop/dev/host_tools_drill.h. The scripts of the two roles, what the two peers do to
// each other, the window's closes, the waits and the verdict; the checks of the menu key and of each tab are in the parts
// (host_tools_drill_shared.h).

#include "coop/dev/host_tools_drill.h"

#include "coop/cheats/cheat_request.h"
#include "coop/commands/command_sync.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/host_tools_drill_input.h"
#include "host_tools_drill_shared.h"
#include "coop/permissions/grants_core.h"
#include "coop/player/players_registry.h"
#include "coop/session/local_grants.h"
#include "coop/session/rig_ready.h"
#include "ui/event_binds.h"
#include "ui/host_tools/host_tools_window.h"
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
namespace EB = ui::event_binds;
namespace CR = ::coop::config_registry;
namespace DC = coop::dev::drill_chat;
namespace G  = coop::permissions::grants;
namespace Hands = coop::dev::host_tools_drill::input;
namespace LG = coop::session::local_grants;
namespace RV = coop::rig_verdict;
namespace SF = ui::native_surface;
namespace W  = ui::host_tools::window;

constexpr const char* kTag = "host-tools";
// The lines the two peers sequence themselves on, with those of host_tools_drill_shared.h.
constexpr const char* kOnEvents = "[HTD] guest on events";
constexpr const char* kHeld = "[HTD] guest held";
constexpr const char* kFailed = "[HTD] failed";
// Time bounds, each INVALID: a step of this peer's own screen, and one that waits on the other player.
constexpr uint64_t kStepBoundMs = 60000;
constexpr uint64_t kPeerBoundMs = 300000;

// The host's script and the guest's.
constexpr Step kHostScript[] = {
    // F1: opens, closes, nothing with the pause menu or a dialog up.
    Step::Ready, Step::KeyOpen, Step::KeyOpened, Step::KeyClose, Step::KeyClosed, Step::KeyPause, Step::KeyPauseShown,
    Step::KeyUnderPause, Step::KeyPauseHeld, Step::KeyPauseGone, Step::KeyDialog, Step::KeyDialogShown, Step::KeyUnderDialog,
    Step::KeyDialogHeld, Step::KeyDialogGone, Step::Open, Step::TabsAtOpen, Step::Listed, Step::SearchFocus, Step::Narrowed,
    Step::Restored, Step::TalkTyped, Step::TalkErased, Step::SearchEscape, Step::SearchLeft, Step::PickRow, Step::Picked,
    Step::CountFocus, Step::CountLetter, Step::CountDigit,
    Step::CountOver, Step::CountLeave, Step::CountHeld, Step::CountOne, Step::CountEscape, Step::CountLeft, Step::SpawnReady,
    Step::Spawn, Step::Spawned, Step::MenuOffered, Step::MenuClick, Step::MenuFollowed, Step::MenuBack, Step::MenuRestored,
    Step::TargetStep, Step::TargetSet, Step::DoubleClick, Step::DoubleSpawned,
    // Events: a safe one run, a dangerous one asked and taken back, a header, the pane's key, a close under a key catch,
    // Complete now.
    Step::PressEvents, Step::DrawnEvents, Step::EventsListed, Step::EventPick, Step::EventPicked, Step::EventRun,
    Step::EventRan, Step::AskPick, Step::AskPicked, Step::AskRun, Step::AskShown, Step::AskBack, Step::AskGone,
    Step::HeaderFold, Step::HeaderFolded, Step::HeaderUnfold, Step::HeaderUnfolded, Step::EventPick, Step::EventPicked,
    Step::PaneBind, Step::PaneCatching, Step::PaneKey, Step::PaneBound, Step::PaneClear, Step::PaneCleared,
    Step::PaneBind, Step::PaneCatching, Step::CloseUnderCatch, Step::CatchCancelled, Step::Reopen, Step::PressEvents,
    Step::EventsListed, Step::CompletePick, Step::CompletePicked, Step::Complete, Step::Completed,
    Step::PressCreatures, Step::DrawnCreatures, Step::CreaturePick, Step::CreaturePicked, Step::CreatureSpawn,
    Step::CreatureSpawned,
    // World.
    Step::PressWorld, Step::DrawnWorld, Step::PointsAdd, Step::PointsAdded, Step::PointsTake, Step::PointsTaken,
    Step::AmountType, Step::AmountAdd, Step::AmountAdded, Step::AmountRemove, Step::AmountRemoved, Step::ClockHour,
    Step::ClockMinute, Step::ClockSet, Step::ClockStands, Step::ClockGuest, Step::BackHour, Step::BackMinute, Step::BackSet,
    Step::BackStands, Step::SnowPress, Step::SnowOn, Step::SnowBack, Step::SnowOff,
    // Myself, then the Developer tab's readout, and the key catch.
    Step::PressMyself, Step::DrawnMyselfTab, Step::Hurt, Step::HealPress, Step::Healed,
    Step::CamPress, Step::CamOn, Step::CamBack, Step::CamOff, Step::PressDeveloper, Step::DrawnDeveloperTab,
    Step::ReadoutPress, Step::ReadoutOn, Step::ReadoutBack, Step::ReadoutOff, Step::CatchBegin, Step::CatchEscape,
    Step::CatchKept, Step::CatchAgain, Step::Bound,
    // The guest's right, then Run it on a dangerous event, the host's last act before the closes.
    Step::Grant, Step::AwaitSpawned, Step::Revoke, Step::AwaitHeld, Step::PressEvents, Step::DangerPick, Step::DangerPicked,
    Step::DangerRun, Step::DangerAsked, Step::DangerRunIt, Step::DangerRan, Step::Escape, Step::Closed, Step::Reopen,
    Step::PressClose, Step::ClosedAgain,
};
constexpr Step kGuestScript[] = {
    Step::Ready, Step::WalkAway, Step::KeyOpen, Step::KeyOpened, Step::KeyClose, Step::KeyClosed, Step::KeyPause,
    Step::KeyPauseShown, Step::KeyUnderPause, Step::KeyPauseHeld, Step::KeyPauseGone, Step::KeyDialog, Step::KeyDialogShown,
    Step::KeyUnderDialog, Step::KeyDialogHeld, Step::KeyDialogGone, Step::Open, Step::TabsAtOpen, Step::DrawnMyself, Step::AwaitClock, Step::WaitGrant,
    Step::Followed, Step::Teleport, Step::Teleported, Step::PressEvents, Step::DrawnEvents, Step::EventsListed,
    Step::PressWorld, Step::DrawnWorld, Step::PressItems, Step::Listed, Step::SearchFocus, Step::Narrowed, Step::PickRow,
    Step::Picked, Step::CountFocus, Step::CountLetter, Step::CountDigit, Step::CountOver, Step::CountLeave, Step::CountHeld,
    Step::CountOne, Step::SpawnReady, Step::Spawn, Step::Spawned, Step::PressEvents, Step::EventsListed, Step::EventPick,
    Step::EventPicked, Step::PaneBind, Step::PaneCatching, Step::OnEvents, Step::AwaitRevoke, Step::FollowedGone,
    Step::Escape, Step::Closed, Step::Reopen, Step::PressClose, Step::ClosedAgain,
};

enum Role { kNone, kHost, kGuest };

std::atomic<int> g_role{kNone};
int              g_at = 0;             // the step of the role's script
uint64_t         g_stepMs = 0;
bool             g_done = false;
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

void End() {
    g_done = true;
    MenuKeyRestore();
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

// The host starts once the guest stands away from it; the guest says so at the end of its walk. A guest's menu key acts
// only where the window holds something of his, so the host first gives him the free camera, and he waits for it.
void Ready() {
    if (!coop::players::Registry::Get().Local() || !ue_wrap::ui_menu::GamemodeMenu() || SF::CoverStands() || SF::ModalShown())
        return;
    if (IsHost()) {
        if (!g.cameraGiven) {
            g.cameraGiven = true;
            coop::command_sync::Submit("mv group default permission set multivoid.dev.local.freecam true");
        }
        if (!DC::SeenHas(kGuestReady)) return;
    } else {
        if (LG::Has(G::Projected::Cheats)) {
            Finish(RV::Outcome::Invalid, "the guest starts with the cheats right; the drill starts without it (not Sandbox)");
            return;
        }
        if (!LG::Has(G::Projected::Freecam)) return;
    }
    Next();
}

void TabsAtOpen() {
    const std::string wanted = Tabs(IsHost() ? "Items Events Creatures World Myself" : "Myself");
    const std::string first = IsHost() ? "Items" : "Myself";
    if (!Await(Strip() == wanted && CurrentTab() == first, "the window shows the tabs '%s' (open: %s), not '%s' (open: %s)",
               Strip().c_str(), CurrentTab().c_str(), wanted.c_str(), first.c_str()))
        return;
    Next();
}

// The open window after the right arrives: the guest's tabs join and the open one stays.
void Followed() {
    if (!Await(Strip() == Tabs("Items Events World Myself") && CurrentTab() == "Myself",
               "the right to cheat arrived and the window shows the tabs '%s' (open: %s)", Strip().c_str(),
               CurrentTab().c_str()))
        return;
    Next();
}

// The open window after the right goes: the tabs of the right leave, Myself takes the open one's place, and the key catch
// the guest began on the Events tab ends with it.
void FollowedGone() {
    if (!Await(Strip() == Tabs("Myself") && CurrentTab() == "Myself",
               "the right to cheat went and the window still shows the tabs '%s' (open: %s)", Strip().c_str(),
               CurrentTab().c_str()))
        return;
    if (!Await(EB::ReadBindView().capturing.empty(), "the right to cheat went and the pane's key catch goes on")) return;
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
        RV::Say(kTag, RV::Outcome::Pass, "host and guest: F1, all tabs, Escape out of boxes, the talk key typed, spawns, the "
                                         "Sandbox switch, events "
                                         "(run, ask, Run it, Complete now, header, Bind, Clear, close under a catch), a "
                                         "creature, points, the clock, snow, Restore, free camera, readout, "
                                         "Teleport, key catch, rights followed, closes");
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
        g.granted = true;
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
        if (!DC::SeenHas(kOnEvents)) return;
        coop::command_sync::Submit("reset net.allow_player_cheats");
        g.granted = false;
        Next();
        return;
    case Step::AwaitHeld:
        if (DC::SeenHas(kHeld)) Next();
        return;
    case Step::WaitGrant:
        if (LG::Has(G::Projected::Cheats)) Next();
        return;
    case Step::OnEvents:
        W::DevNoFollow(NoFollowRed());   // the red: from here the window does not follow a change of right
        DC::Say(kOnEvents);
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
    if (step >= Step::KeyOpen && step <= Step::KeyDialogGone) return false;   // the F1 checks say what stands
    switch (step) {
    case Step::Ready:
    case Step::WalkAway:
    case Step::Open:
    case Step::SearchLeft:
    case Step::CountLeft:
    case Step::CloseUnderCatch:
    case Step::CatchCancelled:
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
    case Step::CloseUnderCatch:
        if (Press(W::DevCloseButton(), "the Close button under a key catch")) Next();
        return;
    case Step::CatchCancelled:
        if (!ClosedHolds() || !Await(EB::ReadBindView().capturing.empty(), "the window closed and its key catch goes on"))
            return;
        UE_LOGI("host_tools_drill: host: the window's close ended its key catch");
        Next();
        return;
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
    case Step::OnEvents:
    case Step::AwaitRevoke: PeerSteps(step); return;
    case Step::Done: return;
    default: break;
    }
    if (MenuKeyStep(step) || ItemsStep(step) || EventsStep(step) || CreaturesStep(step) || WorldStep(step) || MyselfStep(step)) return;
    Finish(RV::Outcome::Invalid, "no part takes step %d", static_cast<int>(step));
}

bool WaitsOnPeer(Step s) {
    return s == Step::Ready || s == Step::AwaitClock || s == Step::ClockGuest || s == Step::WaitGrant ||
           s == Step::AwaitSpawned || s == Step::Revoke || s == Step::AwaitHeld || s == Step::AwaitRevoke;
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

// The box deletes on the character the message loop makes of each Backspace, which queues behind whatever was posted with
// the key, so the text waits for the box to read empty.
bool Retype(void* box, const std::string& now, const char* text, const char* what) {
    if (g.sub == 0) {
        if (!Press(box, what)) return false;
        Posted(Hands::EraseAll());
        g.sub = 1;
        return false;
    }
    if (!Await(!Hands::Pending() && now.empty(), "%s was erased and holds '%s'", what, now.c_str())) return false;
    Posted(Hands::Type(text));
    return true;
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

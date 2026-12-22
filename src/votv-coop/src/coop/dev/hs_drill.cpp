// coop/dev/hs_drill.cpp -- see coop/dev/hs_drill.h.

#include "coop/dev/hs_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_cursor.h"
#include "coop/dev/menu_proceed.h"
#include "hs_drill_detail.h"
#include "coop/dev/posted_click.h"
#include "coop/session/host_intent.h"
#include "coop/session/rig_verdict.h"
#include "ui/native_pointer.h"
#include "ui/host_bar.h"
#include "ui/host_session_settings.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/bound_event.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>

namespace coop::dev::hs_drill {
namespace {

namespace sg = ue_wrap::script_gate;
namespace NS = ui::native_screen;
namespace PC = coop::dev::posted_click;
namespace RV = coop::rig_verdict;
namespace D  = detail;

constexpr const char* kTag = "hs-drill";
// A wait on the window procedure or on a screen (the pointer reaching a button, a press read, a page shown) is bounded by
// ticks; the menu's boot and the world's load by milliseconds. Past a bound the probe ends and says why; it never decides a
// verdict on the product.
constexpr int      kBoundTicks = 600;
constexpr uint64_t kMenuBoundMs = 180000;
constexpr uint64_t kWorldBoundMs = 300000;
constexpr uint64_t kCoverBoundMs = 10000;   // a target read covered at every point of its grid is asked again this long
constexpr uint64_t kEffectBoundMs = 3000;   // a handled release is given this long for its page or selection to follow
constexpr int      kStartPage = 9, kSlotPage = 4;   // ui_menu_C::switcher_widgets: the mode choice and the slot screen

enum class Step { Boot, WaitMenu, Press, Notice, Measure, WaitWorld, AfterDrop, NewSave, Return, Done };
enum class PStep { Aim, Down, Up, Released };

// What is pressed, in order.
// The last two are the host mode's (hs_drill_host): the product's own bar and the session window's Host, pressed as a player does.
// kNotice is pressed between the row and the bar, only while the game's own save notice stands open: its Proceed button.
enum Target { kStart = 0, kStory = 1, kRow = 2, kBar = 3, kHostBtn = 4, kNotice = 5 };

Step    g_step = Step::Boot;
PStep   g_pstep = PStep::Aim;
int     g_target = kStart;
int     g_ticks = 0;            // ticks in the current step
uint64_t g_frame = 0;
uint64_t g_stepMs = 0;          // when the current wait began
bool    g_lockSaid = false;     // the mode lock was logged
uint64_t g_lockMs = 0;          // when Story was first read disabled with tutorial09 listed (0 = not yet)
uint64_t g_coverMs = 0;         // when the current target was first read covered (0 = not covered)
uint64_t g_lastCoverLog = 0;
uint64_t g_handledMs = 0;       // when the release was first read handled, or the bound event called, with its effect still missing
bool    g_noticeBound = false;  // Proceed is pressed by its bound event: its posted click found it covered at every point
void*   g_row = nullptr;
std::wstring g_slot;
PC::Aim g_aim;
std::optional<sg::Hold> g_hold;   // the drill's own, taken only by the plain Play: a host walk leaves the gate to the product's hold
uint64_t g_bootMs = 0;            // when the first tick ran: the bound of the wait on the script gate
bool    g_afterGood = false;      // the walk selects hs_drill_slot_good's row for the plain Play after the version back
bool    g_goodSelected = false;   // ... and has
bool    g_watchSay = false;       // the host button was pressed: a failed notice is the verdict from here
D::HostWalk g_walk;               // what the host walk's verdict keeps between ticks (hs_drill_host.cpp)

bool RowOn() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::hs_drill);
    return s;
}

const char* NameOf(int t) {
    return t == kStart  ? "Start game"
           : t == kStory ? "Story"
           : t == kRow   ? "the slot's row"
           : t == kBar   ? "the host bar"
           : t == kNotice ? "the save notice's Proceed"
                          : "the window's Host";
}

void Go(Step s) {
    g_step = s;
    g_ticks = 0;
    g_stepMs = ::GetTickCount64();
}

void GoP(PStep s) {
    g_pstep = s;
    g_ticks = 0;
}

// The end: the pointer back to the OS, the hold released, the two lines said once.
void End(RV::Outcome outcome, const char* reason) {
    ui::native_pointer::Release();
    UE_LOGI("rig: VERDICT %s DONE -- %s", kTag, reason);
    // The menu-drill wait ends on PASS|FAIL|INVALID only: the same end, in the contract's words.
    RV::Say(kTag, outcome, "%s", reason);
    g_hold.reset();
    Go(Step::Done);
}

void Finish(bool reached, const char* fmt, ...) {
    char reason[300];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(reason, sizeof(reason), fmt, args);
    va_end(args);
    End(reached ? RV::Outcome::Pass : RV::Outcome::Invalid, reason);
}

// A verdict on the product's host intent (the armed and the plain arms): FAIL, decided at the event.
void FinishFail(const char* fmt, ...) {
    char reason[300];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(reason, sizeof(reason), fmt, args);
    va_end(args);
    End(RV::Outcome::Fail, reason);
}

using D::HostMode;   // the arms' rows, read once each (hs_drill_read.cpp)
using D::SpRed;
using D::VersionBack;

// The plain Play is the single-player verdict: the host intent's tallies are judged against what they were when it was called (zero,
// or the dropped intent's own counts after a forced drop), and a plain Play may arm, bind or consume nothing more.
bool g_plain = false;
coop::host_intent::Tally g_base{};

using D::ActiveIndex;   // the screens' reads (hs_drill_read.cpp)
using D::FindRow;
using D::NoticeOpen;

bool Effect(int target, void* menu) {
    switch (target) {
        case kNotice: {
            const std::optional<bool> open = NoticeOpen(menu);
            return open && !*open;
        }
        case kStart: return ActiveIndex(menu) == kStartPage;
        case kStory: return ActiveIndex(menu) == kSlotPage;
        case kBar:   return ui::host_session_settings::IsOpen();
        case kHostBtn: return coop::host_intent::Tallies().armed > 0;
        default:     return g_row && NS::DonorField(NS::DonorField(menu, L"umg_saveSlots"), L"selected") == g_row;
    }
}

// The widget a posted click presses for the current target, or null while it is not there: Start game on the menu, the bar on the
// slot screen, the Host button of the session window.
void* PostedTarget(void* menu) {
    switch (g_target) {
        case kStart:   return NS::DonorField(menu, L"button_start");
        case kBar:     return ui::host_bar::Button();
        case kNotice:  return NS::DonorField(NS::DonorField(menu, L"umg_saveSlots"), L"Button_button");
        case kHostBtn: return ui::host_session_settings::HostButton();
        default:       return nullptr;
    }
}

void DoPlay(void* screen) {
    std::wstring stub, why;
    if (!D::FindStub(screen, L"BndEvt__", L"ComponentBoundEvent_9_OnButtonClickedEvent", "M1 the Play stub", stub, why)) {
        Finish(false, "%ls", why.c_str());
        return;
    }
    UE_LOGI("hs_drill: M1 the Play stub is %s the dump's BndEvt__button_apply_K2Node_ComponentBoundEvent_9_...",
            stub == L"BndEvt__button_apply_K2Node_ComponentBoundEvent_9_OnButtonClickedEvent__DelegateSignature" ? "equal to" : "NOT equal to");
    D::LogLevel("at the slot screen, before the Play");
    D::LogState("before the Play call", screen);
    D::NotePlay(g_frame, ::GetTickCount64());
    bool called = false;
    std::string intentWhy;
    g_plain = true;
    g_base = coop::host_intent::Tallies();
    if (SpRed()) {
        coop::host_intent::Values v;
        v.name     = "hs drill game";
        v.listed   = false;
        v.locked   = coop::config::ResolveFlag(::coop::config_registry::rows::net_lobby_locked);
        v.password = coop::config::ResolveString(::coop::config_registry::rows::net_lobby_password);
        v.direct   = coop::config::ResolveEnum(::coop::config_registry::rows::net_topology) == "lan";
        called = coop::host_intent::Arm(screen, v, intentWhy) && coop::host_intent::Play(intentWhy);
        UE_LOGI("hs_drill: M1 the red's Arm and Play returned %s%s%s", called ? "true" : "FALSE", called ? "" : ": ", intentWhy.c_str());
    } else {
        called = ue_wrap::engine::CallBoundEvent(screen, stub.c_str());
        UE_LOGI("hs_drill: M1 CallBoundEvent('%ls') returned %s", stub.c_str(), called ? "true" : "FALSE");
    }
    D::LogState("after the Play call returned (same frame)", screen);
    D::GateLog("after the Play call returned", ::GetTickCount64());
    if (!called) {
        // The red may FAIL only for its own cause (the armed intent consumed): a setup that did not stand is no verdict.
        if (SpRed()) Finish(false, "the red's intent did not stand: %s", intentWhy.c_str());
        else Finish(false, "the Play stub could not be called");
        return;
    }
    Go(Step::WaitWorld);
}

// The press took its effect: the next target, or the measure once the last one is done.
void Advance() {
    UE_LOGI("hs_drill: %s took its effect", NameOf(g_target));
    PC::Forget(g_aim);
    GoP(PStep::Aim);
    g_coverMs = 0;
    g_handledMs = 0;
    if (g_afterGood && g_target == kRow) {
        // The version arm's second slot is selected: the game's plain Play on it is the single-player check.
        g_afterGood = false;
        g_goodSelected = true;
        Go(Step::AfterDrop);
        return;
    }
    if (g_target == kNotice) {
        UE_LOGI("hs_drill: the save notice closed");
        g_noticeBound = false;
        g_target = kBar;
        Go(Step::Measure);
        return;
    }
    ++g_target;
    if (g_target == kRow && D::NewSaveOn()) {
        Go(Step::NewSave);   // the new-save arm stays on the slot screen and never selects a row
    } else if (g_target == kBar) {
        // The slot row is selected: the slot screen is measured, then (host mode) the bar is pressed, after the game's own save
        // notice is answered when it stands open over the screen.
        Go(HostMode() ? Step::Notice : Step::Measure);
    } else if (g_target == kHostBtn) {
        g_watchSay = true;
        D::NotePlay(g_frame, ::GetTickCount64());
    } else if (g_target > kHostBtn) {
        Go(Step::WaitWorld);
    }
}

// Whether Story may be pressed. The game keeps the button disabled until the main save lists the achievement tutorial09; that is
// its lock on the mode and it is never bypassed: the run ends, naming the field. A listed achievement the game has not yet applied
// is waited for, bounded.
bool StoryUnlocked(void* menu) {
    const D::ModeLock lock = g_lockSaid ? D::ReadModeLock(menu) : D::LogModeLock(menu);
    g_lockSaid = true;
    if (!lock.storyKnown) {
        if (++g_ticks >= kBoundTicks) Finish(false, "the Story button's enabled flag could not be read");
        return false;
    }
    if (lock.storyEnabled) return true;
    if (!lock.achievementsRead) {
        Finish(false, "Story is disabled and save_main's achievementsNames could not be read");
        return false;
    }
    if (!lock.tutorial09) {
        Finish(false, "Story is locked by the game (tutorial not done: save_main.achievementsNames lacks 'tutorial09')");
        return false;
    }
    const uint64_t now = ::GetTickCount64();
    if (g_lockMs == 0) g_lockMs = now;
    if (now - g_lockMs >= kEffectBoundMs) {
        Finish(false, "Story is still disabled %llu ms after save_main lists 'tutorial09'", static_cast<unsigned long long>(now - g_lockMs));
    }
    return false;
}

// Story and the slot row are pressed through the game's own OnClicked handler, the Blueprint stub the button's delegate calls:
// the pointer is not what this probe measures. The effect is then waited for as after a posted click.
void BoundPress(void* menu) {
    void* owner = nullptr;
    const wchar_t* prefix = nullptr;
    if (g_target == kStory) {
        if (!StoryUnlocked(menu)) return;
        owner = NS::DonorField(menu, L"umg_gamemode");
        prefix = L"BndEvt__button_g_storyMode_K2Node_ComponentBoundEvent_";
    } else if (g_target == kNotice) {
        owner = NS::DonorField(menu, L"umg_saveSlots");
        prefix = L"BndEvt__ui_saveSlots_Button_button_K2Node_ComponentBoundEvent_";
    } else {
        owner = g_row;
        prefix = L"BndEvt__button_select_K2Node_ComponentBoundEvent_";
    }
    if (!owner) {
        Finish(false, "the screen that owns the %s button is gone", NameOf(g_target));
        return;
    }
    std::wstring stub, why;
    if (!D::FindStub(owner, prefix, L"_OnButtonClickedEvent", NameOf(g_target), stub, why)) {
        Finish(false, "%ls", why.c_str());
        return;
    }
    const bool called = ue_wrap::engine::CallBoundEvent(owner, stub.c_str());
    UE_LOGI("hs_drill: route: %s is pressed by the bound event '%ls' on %p (the call returned %s)", NameOf(g_target), stub.c_str(), owner,
            called ? "true" : "FALSE");
    if (!called) {
        Finish(false, "the bound event of %s could not be called", NameOf(g_target));
        return;
    }
    g_handledMs = ::GetTickCount64();
    GoP(PStep::Released);
}

// The walk's looks for the rig (`mp.py menudrill --shot-dir` captures the window on each `rig: SHOT <name>` line): the game's
// save notice, the slot screen with the bar, and the session window. The line is said once, the walk waits out the capture, then goes on.
constexpr uint64_t kShotHoldMs = 2500;
constexpr uint64_t kWindowSettleFrames = 30;   // the window's layout is given this many frames after it opens
bool     g_shotNotice = false, g_shotSlot = false, g_shotWin = false;
uint64_t g_shotHoldUntil = 0, g_windowFrame = 0;

// True while the walk waits for the capture named `name`; says the line the first time it is asked.
bool Shooting(const char* name, bool& said, uint64_t now) {
    if (!said) {
        said = true;
        UE_LOGI("rig: SHOT %s", name);
        g_shotHoldUntil = now + kShotHoldMs;
        return true;
    }
    return now < g_shotHoldUntil;
}

// One tick of the window's key steps (hs_drill_window.cpp): its verdict is acted on here, the walk's own state is this file's.
void WindowStep(void* menu) {
    const D::WindowVerdict v = D::WindowTick(menu);
    switch (v.end) {
        case D::WindowEnd::Going:
        case D::WindowEnd::Done:    return;
        case D::WindowEnd::Fail:    FinishFail("%s", v.reason.c_str()); return;
        case D::WindowEnd::Invalid: Finish(false, "%s", v.reason.c_str()); return;
        case D::WindowEnd::Press:
            // The window is closed: the walk presses the bar again, and the window's steps go on when it opens.
            UE_LOGI("hs_drill: %s", v.reason.c_str());
            g_target = kBar;
            g_windowFrame = 0;
            g_watchSay = false;
            g_coverMs = 0;
            g_handledMs = 0;
            PC::Forget(g_aim);
            GoP(PStep::Aim);
            return;
    }
}

// One tick of one press. Start game is a posted click: aim, down, up (once Slate took the press), then the effect or, when the
// click has been handled with none, the end. The others are a bound event and then the effect.
void PressTick(void* menu) {
    if (g_target == kStory || g_target == kRow || (g_target == kNotice && g_noticeBound)) {
        if (g_pstep == PStep::Aim) {
            BoundPress(menu);
            return;
        }
        if (Effect(g_target, menu)) {
            Advance();
            return;
        }
        const uint64_t waited = ::GetTickCount64() - g_handledMs;
        if (waited >= kEffectBoundMs) {
            Finish(false, "the bound event of %s returned and its page or selection did not follow within %llu ms, switcher index %d",
                   NameOf(g_target), static_cast<unsigned long long>(waited), ActiveIndex(menu));
        }
        return;
    }
    void* const w = PostedTarget(menu);
    // From its first step to the window opened again, the window's key steps own the ticks (the window is closed in between).
    if (g_target == kHostBtn && D::WindowStarted() && !D::WindowDone()) {
        WindowStep(menu);
        return;
    }
    if (g_target == kHostBtn && w) {
        if (g_windowFrame == 0) g_windowFrame = g_frame;
        if (g_frame - g_windowFrame < kWindowSettleFrames) return;
        if (Shooting("host-window", g_shotWin, ::GetTickCount64())) return;
        if (!D::WindowDone()) {
            WindowStep(menu);   // the window's keys are put through their steps once, before the Host press
            return;
        }
    }
    if (!w) {
        if (++g_ticks >= kBoundTicks) Finish(false, "the widget for %s never resolved", NameOf(g_target));
        return;
    }
    switch (g_pstep) {
        case PStep::Aim:
            switch (PC::AimAtWidget(g_aim, w)) {
                case PC::Aimed::NoWindow: Finish(false, "the game window was not found to post to"); return;
                case PC::Aimed::Covered: {
                    if (g_target == kNotice) {
                        // The notice's own button reads covered at every point: pressed by its bound event, as Story is.
                        UE_LOGI("hs_drill: %s is covered at every point tried; pressing it by its bound event", NameOf(g_target));
                        D::LogCover(NameOf(g_target), w);
                        g_noticeBound = true;
                        PC::Forget(g_aim);
                        g_ticks = 0;
                        return;
                    }
                    // A page still coming in covers its buttons for a moment: a wait, bounded, and each second says what covers.
                    const uint64_t now = ::GetTickCount64();
                    if (g_coverMs == 0) g_coverMs = now;
                    if (now - g_lastCoverLog >= 1000) {
                        g_lastCoverLog = now;
                        UE_LOGI("hs_drill: %s is covered at every point tried (+%llu ms); asking again", NameOf(g_target),
                                static_cast<unsigned long long>(now - g_coverMs));
                        D::LogCover(NameOf(g_target), w);
                    }
                    if (now - g_coverMs >= kCoverBoundMs) {
                        Finish(false, "%s: %s for %llu s (hs_drill: cover lines name what covers it)", NameOf(g_target),
                               PC::kCoveredText, static_cast<unsigned long long>(kCoverBoundMs / 1000));
                        return;
                    }
                    PC::Forget(g_aim);   // the grid starts again from the centre
                    g_ticks = 0;
                    return;
                }
                case PC::Aimed::Wait:
                    if (++g_ticks >= kBoundTicks) Finish(false, "the pointer never reached %s", NameOf(g_target));
                    return;
                case PC::Aimed::On:
                    g_coverMs = 0;
                    UE_LOGI("hs_drill: route: %s is pressed by a posted click", NameOf(g_target));
                    UE_LOGI("hs_drill: the pointer is on %s (%p) at client (%ld,%ld) -- pressing", NameOf(g_target), w, g_aim.x, g_aim.y);
                    GoP(PStep::Down);
                    return;
            }
            return;
        case PStep::Down:
            switch (PC::PostDown(g_aim, w)) {
                case PC::Pressed::Sent:     GoP(PStep::Up); return;
                case PC::Pressed::Moved:    GoP(PStep::Aim); return;
                case PC::Pressed::NoWindow: Finish(false, "the game window was not found to post to"); return;
            }
            return;
        case PStep::Up:
            switch (PC::AwaitPress(g_aim, w, NameOf(g_target))) {
                case PC::Landing::Wait:   return;
                case PC::Landing::Lost:   GoP(PStep::Aim); return;
                case PC::Landing::GaveUp: Finish(false, "%s", PC::kNeverPressedText); return;
                case PC::Landing::Landed: break;
            }
            if (!PC::PostUp(g_aim)) {
                Finish(false, "the game window was not found to post to");
                return;
            }
            GoP(PStep::Released);
            return;
        case PStep::Released:
            if (Effect(g_target, menu)) {
                Advance();
                return;
            }
            if (PC::ClickHandled(g_aim)) {
                // The page switch can follow the handled release by a tick or more: poll the effect, bounded.
                const uint64_t handledNow = ::GetTickCount64();
                if (g_handledMs == 0) g_handledMs = handledNow;
                if (handledNow - g_handledMs >= kEffectBoundMs) {
                    if (const char* lost = PC::LostClick()) {
                        Finish(false, "%s: %s", NameOf(g_target), lost);
                        return;
                    }
                    Finish(false, "the click on %s was handled and its page or selection did not follow within %llu ms, switcher index %d",
                           NameOf(g_target), static_cast<unsigned long long>(handledNow - g_handledMs), ActiveIndex(menu));
                }
                return;
            }
            if (++g_ticks >= kBoundTicks) Finish(false, "the posted release on %s was never handled", NameOf(g_target));
            return;
    }
}

}  // namespace

void Tick() {
    if (!RowOn() || g_step == Step::Done) return;
    ++g_frame;
    D::NoteFrame(g_frame);
    const uint64_t now = ::GetTickCount64();

    // The busy-port arm's refusal is read off the window the press was made in, before the press is judged as one with no effect.
    if (g_watchSay && g_step == Step::Press && D::PortBusyArm()) {
        const D::ArmResult r = D::PortBusyTick();
        if (r.end == D::ArmEnd::Pass) End(RV::Outcome::Pass, r.reason.c_str());
        else if (r.end == D::ArmEnd::Fail) FinishFail("%s", r.reason.c_str());
        else if (r.end == D::ArmEnd::Invalid) Finish(false, "%s", r.reason.c_str());
        if (r.end != D::ArmEnd::Going) return;
    }

    // The window's Host was pressed and its start was refused before anything armed. A drop after the arm (the forced early
    // return, the version panel's Back) says "Could not start" too; that one is the drop's own line, judged by the world step.
    if (std::string said; g_watchSay && g_step == Step::Press && coop::host_intent::Tallies().dropped == 0 &&
                          D::HostStartFailed(said)) {
        FinishFail("the host start said: %s", said.c_str());
        return;
    }

    switch (g_step) {
        case Step::Boot: {
            if (g_bootMs == 0) g_bootMs = now;
            const std::string slot = coop::config::ResolveString(::coop::config_registry::rows::hs_drill_slot);
            g_slot.assign(slot.begin(), slot.end());   // a slot name is ASCII
            if (g_slot.empty()) {
                Finish(false, "hs_drill_slot is empty");
                return;
            }
            coop::dev::drill_cursor::EnsureInstalled();
            if (!coop::dev::drill_cursor::Installed()) {
                Finish(false, "the drill cursor is not installed: run with drill_cursor=1");
                return;
            }
            if (VersionBack() && coop::config::ResolveString(::coop::config_registry::rows::hs_drill_slot_good).empty()) {
                Finish(false, "hs_drill_slot_good is empty");
                return;
            }
            if (!sg::IsInstalled()) {
                // Nothing announces a gate that never installs: the wait ends INVALID, with its reason, at the menu's own bound.
                if (now - g_bootMs >= kMenuBoundMs) Finish(false, "the script gate was not installed within %llu s", static_cast<unsigned long long>(kMenuBoundMs / 1000));
                return;
            }
            // The gate is the product's to hold on a host walk (and on the red that arms the intent), so that a leaked or missing hold
            // of the host intent changes a verdict; the plain Play holds it for the loadLevel lines it logs.
            if (!HostMode() && !SpRed()) g_hold.emplace("hs_drill");
            if (HostMode()) D::HostBegin();
            if (std::string why; D::PortBusyArm() && !D::PortBusyHold(why)) {
                Finish(false, "%s", why.c_str());
                return;
            }
            D::GateBegin(now);
            if (!D::InstallWatches()) {
                Finish(false, "the gate refused the watch on lib_C::loadLevel");
                return;
            }
            UE_LOGI("hs_drill: start, slot '%ls'", g_slot.c_str());
            Go(Step::WaitMenu);
            return;
        }

        case Step::WaitMenu: {
            void* const menu = ue_wrap::ui_menu::GamemodeMenu();
            if (!menu || ue_wrap::ui_menu::IsPauseInstance(menu) || !NS::DonorField(menu, L"button_start") ||
                !NS::DonorField(menu, L"umg_saveSlots") || (HostMode() && !ui::host_bar::Button()) ||
                // An armed menu helper stages the menu after it is up (it injects the Join button and can reset the switcher);
                // pressing before its ready point presses a menu that is about to change. Unarmed, there is no staging to wait on.
                (coop::dev::menu_proceed::Armed() && !coop::dev::menu_proceed::Ready())) {
                if (now - g_stepMs >= kMenuBoundMs) Finish(false, "the main menu never came up and staged (helper armed %d, ready %d)", coop::dev::menu_proceed::Armed() ? 1 : 0, coop::dev::menu_proceed::Ready() ? 1 : 0);
                return;
            }
            D::LogLevel("at the main menu");
            UE_LOGI("hs_drill: main menu %p, switcher page %d, ui_saveSlots_C::Construct fired %u time(s)", menu, ActiveIndex(menu),
                    D::Constructs());
            g_target = kStart;
            GoP(PStep::Aim);
            Go(Step::Press);
            return;
        }

        case Step::Press: {
            void* const menu = ue_wrap::ui_menu::GamemodeMenu();
            if (!menu || ue_wrap::ui_menu::IsPauseInstance(menu)) {
                // The window's Host arms the intent and runs the game's Play in one frame, and the level travel can take the menu
                // before this step reads the press's effect: an armed intent IS that effect, so the walk goes on to the world.
                if (g_target == kHostBtn && coop::host_intent::Tallies().armed > 0) {
                    UE_LOGI("hs_drill: the window's Host took its effect (the intent armed) as the menu went away");
                    ++g_target;
                    Go(Step::WaitWorld);
                    return;
                }
                Finish(false, "the main menu went away during the walk");
                return;
            }
            if (g_target == kRow && !g_row) {
                std::wstring listed;
                void* const screen = NS::DonorField(menu, L"umg_saveSlots");
                g_row = FindRow(screen, g_slot, listed);
                if (!g_row) {
                    if (++g_ticks >= kBoundTicks) Finish(false, "the slot '%ls' is not in the slot list (it holds: %ls)", g_slot.c_str(), listed.c_str());
                    return;
                }
                g_ticks = 0;
                UE_LOGI("hs_drill: the slot's row is %p", g_row);
            }
            PressTick(menu);
            return;
        }

        case Step::Notice: {
            void* const menu = ue_wrap::ui_menu::GamemodeMenu();
            if (!menu || ue_wrap::ui_menu::IsPauseInstance(menu)) {
                Finish(false, "the main menu went away during the walk");
                return;
            }
            // The game's save notice is answered as a player answers it: its Proceed pressed, the check never ticked and the
            // profile's flag never written by this probe.
            const std::optional<bool> open = NoticeOpen(menu);
            if (!open) {
                if (++g_ticks >= kBoundTicks) Finish(false, "the slot screen's save notice (canvas_saveMessage) could not be read");
                return;
            }
            if (!*open) {
                Go(Step::Measure);
                return;
            }
            // Shot first: the game's own modal, which the native dialogs take their look from.
            if (Shooting("hs-notice", g_shotNotice, ::GetTickCount64())) return;
            UE_LOGI("hs_drill: the save notice is open; pressing Proceed");
            g_target = kNotice;
            g_noticeBound = false;
            PC::Forget(g_aim);
            GoP(PStep::Aim);
            Go(Step::Press);
            return;
        }

        case Step::Measure: {
            void* const menu = ue_wrap::ui_menu::GamemodeMenu();
            void* const screen = NS::DonorField(menu, L"umg_saveSlots");
            void* const play = NS::DonorField(screen, L"button_play");
            if (!screen || !play) {
                Finish(false, "the slot screen or its Play button is gone");
                return;
            }
            // The layout has settled when the pointer can be aimed on the button (the rect is the same on two calls). It is
            // measured once: after the M2 lines the pointer is released, so a later aim would wait again while the shot is taken.
            if (!g_shotSlot) {
                const PC::Aimed a = PC::AimAtWidget(g_aim, play);
                if (a == PC::Aimed::Wait) {
                    if (++g_ticks >= kBoundTicks) Finish(false, "the slot screen's layout never settled");
                    return;
                }
                UE_LOGI("hs_drill: M2 the game window's client is %ldx%ld; button_play rect (%.1f,%.1f %.1fx%.1f) in client pixels (aim %d)",
                        g_aim.clientW, g_aim.clientH, g_aim.rectX, g_aim.rectY, g_aim.rectW, g_aim.rectH, static_cast<int>(a));
                ui::native_pointer::Release();
                D::LogSlotScreen(screen, play);
            }
            if (HostMode()) {
                if (Shooting("hs-slot-bar", g_shotSlot, now)) return;
                // The host mode goes on through the product's own controls: the bar, then the window's Host.
                PC::Forget(g_aim);
                GoP(PStep::Aim);
                Go(Step::Press);
                return;
            }
            DoPlay(screen);
            return;
        }

        case Step::WaitWorld: {
            std::string summary;
            const coop::host_intent::Tally t = coop::host_intent::Tallies();
            if (!g_plain) {
                // The host walk's verdict (hs_drill_host.cpp) answers; the walk acts on its end.
                const D::HostVerdict v = D::HostTick(g_walk, t, g_frame, now, g_stepMs);
                // A hosted round is over the travel: the Host window's surface must be gone (released with the level, or closed
                // before the Play); only a count above what the other owners held before it fails.
                int held = 0, before = 0;
                if ((v.end == D::HostEnd::Pass || v.end == D::HostEnd::Return) && D::SurfaceHeld(held, before)) {
                    FinishFail("%d native surface(s) held after the travel to the hosted world, %d before the Host window", held, before);
                    return;
                }
                switch (v.end) {
                    case D::HostEnd::Wait:    break;
                    case D::HostEnd::Pass:    Finish(true, "%s", v.reason.c_str()); break;
                    case D::HostEnd::Fail:    FinishFail("%s", v.reason.c_str()); break;
                    case D::HostEnd::Invalid: Finish(false, "%s", v.reason.c_str()); break;
                    case D::HostEnd::Plain:   Go(Step::AfterDrop); break;
                    case D::HostEnd::Return:  Go(Step::Return); break;
                }
                return;
            }
            // The plain Play is single player: any intent consumed, dropped, armed or bound since the Play call is the FAIL, said
            // the moment it is counted. The plain-Play red (hs_sp_red) arms an intent itself, and may FAIL only for its own cause, the
            // consume: any other end of it is INVALID.
            const auto redElse = [](const char* what) {
                if (!SpRed()) return false;
                Finish(false, "the plain-Play red ended on %s, not on the consume of the intent it armed", what);
                return true;
            };
            if (t.consumed > g_base.consumed) {
                FinishFail("intent consumed after a plain Play (armed %u, bound %u, consumed %u)", t.armed - g_base.armed,
                           t.bound - g_base.bound, t.consumed - g_base.consumed);
                return;
            }
            if (t.dropped > g_base.dropped) {
                if (redElse("a drop")) return;
                FinishFail("intent dropped after a plain Play (%s)", coop::host_intent::LastDropWhy());
                return;
            }
            if (D::WatchWorld(g_frame, now, summary)) {
                if (redElse("the world's Gameplay edge")) return;
                if (t.armed > g_base.armed || t.bound > g_base.bound) {
                    FinishFail("a plain Play armed or bound an intent (armed %u, bound %u)", t.armed - g_base.armed,
                               t.bound - g_base.bound);
                    return;
                }
                if (t.worldReadyNoIntent <= g_base.worldReadyNoIntent) {
                    FinishFail("the world read Gameplay and no `hs: world ready, no intent` came");
                    return;
                }
                D::GateLog("at Gameplay", now);
                D::LogLevel("at Gameplay");
                Finish(true, "%s; ui_saveSlots_C::Construct fired %u time(s), lib_C::loadLevel POST %u time(s)", summary.c_str(),
                       D::Constructs(), D::LoadLevels());
                return;
            }
            if (now - g_stepMs >= kWorldBoundMs) Finish(false, "the world never read Gameplay within the bound after the Play call");
            return;
        }

        case Step::AfterDrop: {
            // The dropped intent left the Start game screen standing: the game's plain Play on the same slot is the single-player
            // check that nothing of the drop stays armed.
            void* const menu = ue_wrap::ui_menu::GamemodeMenu();
            void* const screen = menu ? NS::DonorField(menu, L"umg_saveSlots") : nullptr;
            if (!screen) {
                if (now - g_stepMs >= kEffectBoundMs) Finish(false, "the slot screen is gone after the dropped intent");
                return;
            }
            if (VersionBack() && !g_goodSelected) {
                // The panel's Back cleared the game's slot and save but left the mismatched row selected: the plain Play is on the
                // good slot, whose row is selected the way the walk selected the first.
                const std::string good = coop::config::ResolveString(::coop::config_registry::rows::hs_drill_slot_good);
                g_slot.assign(good.begin(), good.end());
                g_row = nullptr;
                g_afterGood = true;
                g_target = kRow;
                g_coverMs = 0;
                g_handledMs = 0;
                PC::Forget(g_aim);
                GoP(PStep::Aim);
                Go(Step::Press);
                return;
            }
            DoPlay(screen);
            return;
        }

        case Step::NewSave: {
            void* const menu = ue_wrap::ui_menu::GamemodeMenu();
            if (!menu || ue_wrap::ui_menu::IsPauseInstance(menu)) {
                Finish(false, "the main menu went away during the walk");
                return;
            }
            const D::ArmResult r = D::NewSaveTick(menu);
            if (r.end == D::ArmEnd::Pass) Finish(true, "%s", r.reason.c_str());
            else if (r.end == D::ArmEnd::Fail) FinishFail("%s", r.reason.c_str());
            else if (r.end == D::ArmEnd::Invalid) Finish(false, "%s", r.reason.c_str());
            return;
        }

        case Step::Return: {
            // Round one is hosted: the walk leaves for the main menu through the pause menu's own Menu button, the game's quit to menu, and
            // goes through the same screens again on the menu that is built fresh.
            void* const pause = ue_wrap::ui_menu::PauseMenu();
            if (!pause) {
                if (++g_ticks >= kBoundTicks) Finish(false, "the pause menu was not there to leave for the menu");
                return;
            }
            std::wstring stub, why;
            if (!D::FindStub(pause, L"BndEvt__button_Menu_K2Node_ComponentBoundEvent_", L"_OnButtonClickedEvent", "the pause menu's Menu", stub,
                             why)) {
                Finish(false, "%ls", why.c_str());
                return;
            }
            const bool called = ue_wrap::engine::CallBoundEvent(pause, stub.c_str());
            UE_LOGI("hs_drill: round %u is hosted; the pause menu's Menu is pressed by the bound event '%ls' (the call returned %s)", g_walk.round,
                    stub.c_str(), called ? "true" : "FALSE");
            if (!called) {
                Finish(false, "the bound event of the pause menu's Menu could not be called");
                return;
            }
            ++g_walk.round;
            g_target = kStart;
            g_row = nullptr;
            g_noticeBound = false;
            g_windowFrame = 0;
            g_watchSay = false;
            g_coverMs = 0;
            g_handledMs = 0;
            PC::Forget(g_aim);
            GoP(PStep::Aim);
            Go(Step::WaitMenu);
            return;
        }

        case Step::Done:
            return;
    }
}

}  // namespace coop::dev::hs_drill

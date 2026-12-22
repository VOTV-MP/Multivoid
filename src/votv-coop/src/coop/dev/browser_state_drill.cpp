// coop/dev/browser_state_drill.cpp -- see coop/dev/browser_state_drill.h.

#include "coop/dev/browser_state_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/session/rig_verdict.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_screen_page.h"      // kMaxBlindTicks: what the bound leg counts to
#include "ui/server_browser_native.h"   // Close: the hide leg's request
#include "ui/server_browser_surface.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"

#include <windows.h>

#include <cstdint>
#include <string>

namespace coop::dev::browser_state_drill {
namespace {

namespace RV = coop::rig_verdict;
namespace U  = ue_wrap::umg;

constexpr const char* kTag = "browser-state";
// Every wait of the drill is bounded by this, counted from the step's own start: a step that waits on
// something that never comes ends INVALID and names it. The menu is up and the button injected within a
// boot's worth of ticks.
constexpr uint64_t kBoundMs = 90000;
// The page the leave leg moves the switcher to: the main menu, where the browser's prior index sits.
constexpr int32_t kLeavePage = 0;
// ESlateVisibility::HitTestInvisible: what the block asks of the button, and what the game must report.
constexpr uint8_t kHitTestInvisible = 3;
// How many blind ticks past the owner's bound the bound leg allows before it calls the bound missing.
constexpr int kBoundSlackTicks = 8;

enum class Arm { Off, Green, RedPrior, RedBlock, RedHold, RedHide, RedBound };

Arm WhichArm() {
    static const Arm a = [] {
        const std::string s = coop::config::ResolveEnum(::coop::config_registry::rows::browser_state_drill);
        if (s == "green") return Arm::Green;
        if (s == "red_prior") return Arm::RedPrior;
        if (s == "red_block") return Arm::RedBlock;
        if (s == "red_hold") return Arm::RedHold;
        if (s == "red_hide") return Arm::RedHide;
        if (s == "red_bound") return Arm::RedBound;
        return Arm::Off;
    }();
    return a;
}

enum class Step {
    WaitReady, WaitShown, JudgeBlock, WaitTaken, JudgeHold, WaitLeave, JudgeLeave,
    WaitReshown, JudgeHeld, JudgeHidden, WaitReshownBound, JudgeBound, WaitRevivedBound, JudgeBoundHide,
    JudgePrior, Done
};

// What each step waits for, for the INVALID line that names it.
const char* StepWaits(Step s) {
    switch (s) {
    case Step::WaitReady:        return "the Join a game button to be injected";
    case Step::WaitShown:        return "the browser to show";
    case Step::JudgeBlock:       return "the block leg's read";
    case Step::WaitTaken:        return "a menu tick to take the failed read";
    case Step::JudgeHold:        return "the hold leg's read";
    case Step::WaitLeave:        return "the switcher to read the page it was moved to";
    case Step::JudgeLeave:       return "the leave leg's read";
    case Step::WaitReshown:      return "the browser to show again for the hide leg";
    case Step::JudgeHeld:        return "the next Hide to take the failed read";
    case Step::JudgeHidden:      return "a working read of the switcher's page";
    case Step::WaitReshownBound: return "the browser to show again for the bound leg";
    case Step::JudgeBound:       return "the browser to give its latch up";
    case Step::WaitRevivedBound: return "the browser to come back after the bound leg";
    case Step::JudgeBoundHide:   return "the browser to give its latch up with its Hide held";
    case Step::JudgePrior:       return "the first Show to be refused for want of a page to return to";
    case Step::Done:             return "nothing";
    }
    return "?";
}

// Game thread only: Tick and the Take* calls are all made from the menu tick.
Step     g_step = Step::WaitReady;
uint64_t g_stepMs = 0;         // when the current step began
bool     g_failRead = false;   // asked for, not yet consumed by BeginMenuTick
bool     g_failHide = false;   // asked for, not yet consumed by the next Hide's read
bool     g_failForGood = false;   // the bound leg: every tick's read fails until it is switched off
bool     g_failHideForGood = false;   // the bound leg's second half: every hide-time read fails
bool     g_failPrior = false;  // asked for, not yet consumed by the next Show's read
int      g_boundTicks = 0;     // ticks the bound leg has run blind

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

void Fail(const char* leg, const char* what) {
    RV::Say(kTag, RV::Outcome::Fail, "%s: %s", leg, what);
    g_failForGood = false;
    g_failHideForGood = false;
    Go(Step::Done);
}

}  // namespace

bool Disabled(Fix fix) {
    const Arm a = WhichArm();
    switch (fix) {
    case Fix::Block: return a == Arm::RedBlock;
    case Fix::Hold:  return a == Arm::RedHold;
    case Fix::Hide:  return a == Arm::RedHide;
    case Fix::Bound: return a == Arm::RedBound;
    case Fix::Prior: return a == Arm::RedPrior;
    }
    return false;
}

bool TakeUnusablePriorRead() {
    if (!g_failPrior) return false;
    g_failPrior = false;
    UE_LOGI("browser-state: the next Show's switcher index read works but answers the browser's own page");
    return true;
}

bool TakeFailedHideRead() {
    if (g_failHideForGood) return true;   // the bound leg: said once when it starts, not per read
    if (!g_failHide) return false;
    g_failHide = false;
    UE_LOGI("browser-state: the next Hide's switcher index read fails");
    return true;
}

bool TakeFailedRead() {
    if (g_failForGood) return true;   // the bound leg: said once when it starts, not per tick
    if (!g_failRead) return false;
    g_failRead = false;
    UE_LOGI("browser-state: one switcher index read fails now (answers -1, as a faulted dispatch does)");
    return true;
}

void Tick(void* menu, void* switcher, bool shown) {
    if (WhichArm() == Arm::Off || g_step == Step::Done || !menu || !switcher) return;
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();

    if (::GetTickCount64() - g_stepMs > kBoundMs) {
        RV::Say(kTag, RV::Outcome::Invalid, "timed out waiting for %s (step %d)", StepWaits(g_step),
                static_cast<int>(g_step));
        g_failForGood = false;
        g_failHideForGood = false;
        Go(Step::Done);
        return;
    }

    switch (g_step) {
    case Step::WaitReady:
        // The button is part of the leg being judged, so it must exist before the browser opens.
        if (!coop::multiplayer_menu::IsInjectedInto(menu)) return;
        if (coop::multiplayer_menu::IsLineHidden()) {
            RV::Say(kTag, RV::Outcome::Invalid, "multiplayer_menu_off is on: there is no Join a game button to judge");
            Go(Step::Done);
            return;
        }
        // The very first Show of the process has no prior page yet: its read is made to work but name none.
        UE_LOGI("browser-state: arm %d -- opening the browser the way the Join a game button does, its first "
                "Show reading no page to return to", static_cast<int>(WhichArm()));
        g_failPrior = true;
        ui::server_browser_surface::Open();
        Go(Step::JudgePrior);
        return;

    case Step::JudgePrior:
        if (g_failPrior) return;   // the Show has not run yet
        if (shown) {
            Fail("prior", "the browser opened although no page was known to return to");
            return;
        }
        UE_LOGI("browser-state: prior leg ok -- the browser did not open with no page to hand back to; "
                "the next good read opens it");
        Go(Step::WaitShown);
        return;

    case Step::WaitShown:
        // The menu's post-tick block update runs after this tick's browser, so it is read on the next one.
        if (shown) Go(Step::JudgeBlock);
        return;

    case Step::JudgeBlock:
    {
        // Judged on the GAME's value, not on our flag: the flag says what we asked for, the button's own
        // ESlateVisibility says whether the game now refuses it hits. Both are logged.
        const bool ourFlag = coop::multiplayer_menu::IsButtonInputBlocked();
        const std::optional<uint8_t> vis = coop::multiplayer_menu::ButtonVisibility();
        UE_LOGI("browser-state: block leg reads -- our flag=%d, the game's button visibility=%d (0 Visible, "
                "1 Collapsed, 2 Hidden, 3 HitTestInvisible, 4 SelfHitTestInvisible)", ourFlag ? 1 : 0,
                vis ? static_cast<int>(*vis) : -1);
        if (!vis) {
            RV::Say(kTag, RV::Outcome::Invalid, "the Join a game button's visibility could not be read");
            Go(Step::Done);
            return;
        }
        if (*vis != kHitTestInvisible) {
            Fail("block", "the game still reports the Join a game button as hit-testable while the native "
                          "browser showed");
            return;
        }
        UE_LOGI("browser-state: block leg ok -- the game reports the button HitTestInvisible while the browser shows");
        g_failRead = true;
        Go(Step::WaitTaken);
        return;
    }

    case Step::WaitTaken:
        // The failed read lands in BeginMenuTick, before this tick's browser reconcile; the effect is read next.
        if (!g_failRead) Go(Step::JudgeHold);
        return;

    case Step::JudgeHold:
        if (!shown) {
            Fail("hold", "one failed switcher index read dropped the browser's shown latch");
            return;
        }
        UE_LOGI("browser-state: hold leg ok -- the browser stayed shown across a failed index read");
        if (!U::SwitcherSetIndex(switcher, kLeavePage)) {
            RV::Say(kTag, RV::Outcome::Invalid, "the switcher refused the move to page %d", kLeavePage);
            Go(Step::Done);
            return;
        }
        Go(Step::WaitLeave);
        return;

    case Step::WaitLeave:
        // The reconcile that reads the new index runs after this tick's call, so the effect is read next.
        if (U::SwitcherIndex(switcher) == kLeavePage) Go(Step::JudgeLeave);   // no reading: waits on
        return;

    case Step::JudgeLeave:
        if (shown) {
            Fail("leave", "the switcher moved to another page and the browser still says it is shown");
            return;
        }
        UE_LOGI("browser-state: leave leg ok -- a real move off the browser's index closes it");
        ui::server_browser_surface::Open();
        Go(Step::WaitReshown);
        return;

    case Step::WaitReshown:
        // The Close is consumed at the start of the next menu tick, where its Hide's read fails.
        if (!shown) return;
        g_failHide = true;
        ui::server_browser_native::Close();
        Go(Step::JudgeHeld);
        return;

    case Step::JudgeHeld:
        if (g_failHide) return;   // the Hide has not run yet
        if (!shown) {
            Fail("hide", "a Hide whose index read failed closed the browser on its own page");
            return;
        }
        UE_LOGI("browser-state: hide leg: the browser held across the failed read; the retry restores the page");
        Go(Step::JudgeHidden);
        return;

    case Step::JudgeHidden: {
        // The retry ran after the previous tick's drill call, with a read that works.
        const std::optional<int32_t> page = U::SwitcherIndex(switcher);
        if (!page) return;
        if (shown || *page != kLeavePage) {
            Fail("hide", "the retried Hide did not close the browser and hand the switcher back");
            return;
        }
        UE_LOGI("browser-state: hide leg ok -- the held Hide restored page %d", kLeavePage);
        ui::server_browser_surface::Open();
        Go(Step::WaitReshownBound);
        return;
    }

    case Step::WaitReshownBound:
        if (!shown) return;
        UE_LOGI("browser-state: bound leg -- every switcher index read now fails, for good; the browser must "
                "give its latch up after %d blind ticks", ui::native_screen::PageOwner::kMaxBlindTicks);
        g_boundTicks = 0;
        g_failForGood = true;
        Go(Step::JudgeBound);
        return;

    case Step::JudgeBound:
        // Decided by the count of failed reads, not by a clock: the screen must let go within its own
        // bound (the page owner's), and a few ticks of slack past it say the bound is missing.
        ++g_boundTicks;
        if (!shown) {
            g_failForGood = false;
            UE_LOGI("browser-state: bound leg ok -- the browser gave its latch up after %d blind ticks",
                    g_boundTicks);
            Go(Step::WaitRevivedBound);
            return;
        }
        if (g_boundTicks > ui::native_screen::PageOwner::kMaxBlindTicks + kBoundSlackTicks) {
            Fail("bound", "the browser kept its shown latch through reads that failed for good");
        }
        return;

    case Step::WaitRevivedBound:
        // Reads work again and the switcher is still on the browser's page, so the screen is revived.
        if (!shown) return;
        UE_LOGI("browser-state: bound leg, held hide -- every hide-time read now fails, for good, with a Close "
                "outstanding; the browser must give its latch up after %d blind ticks",
                ui::native_screen::PageOwner::kMaxBlindTicks);
        g_boundTicks = 0;
        g_failHideForGood = true;
        ui::server_browser_native::Close();
        Go(Step::JudgeBoundHide);
        return;

    case Step::JudgeBoundHide:
        ++g_boundTicks;
        if (!shown) {
            g_failHideForGood = false;
            UE_LOGI("browser-state: bound leg ok -- the held Hide gave the latch up after %d ticks",
                    g_boundTicks);
            RV::Say(kTag, RV::Outcome::Pass, "prior, block, hold, leave, hide and bound held");
            Go(Step::Done);
            return;
        }
        if (g_boundTicks > ui::native_screen::PageOwner::kMaxBlindTicks + kBoundSlackTicks)
            Fail("bound-hide", "the browser kept its latch through a Hide whose reads failed for good");
        return;

    case Step::Done:
        return;
    }
}

}  // namespace coop::dev::browser_state_drill

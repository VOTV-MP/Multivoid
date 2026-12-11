// ui/native_screen_page.cpp -- see ui/native_screen_page.h.

#include "ui/native_screen_page.h"

#include "coop/dev/browser_state_drill.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"

#include <optional>

namespace ui::native_screen {
namespace {

namespace D = coop::dev::browser_state_drill;

enum class OnPage { Yes, No, Unknown };

// Whether the switcher is on `page` this tick. Unknown is a failed read: nothing is concluded from it.
OnPage OnOurPage(int32_t page) {
    const std::optional<int32_t> live = ActiveIndex();
    if (!live) {
        // Dev red arm of the browser-state drill (a probe, exempt from RULE 2): the old contract, where no
        // reading was -1 and so "not ours".
        return D::Disabled(D::Fix::Hold) ? OnPage::No : OnPage::Unknown;
    }
    return *live == page ? OnPage::Yes : OnPage::No;
}

// The page a screen returns to when it hides, recorded at its first show. `live` is what the switcher reads
// then; it is the answer except when it is our own page (a sibling can hand the index back before an open
// intent is consumed, and recording ourselves would make the hide move nothing) or absent or negative (a
// failed read must not poison the return for the menu's life). Keeping `previous` in those cases is still
// correct or still -1.
int32_t SafePrior(std::optional<int32_t> live, int32_t ourIndex, int32_t previous) {
    if (!live || *live < 0 || *live == ourIndex) return previous;
    return *live;
}

// Reads the page and, when it is still `ourIndex`, writes `priorIndex` (never a negative). `seen` is the page
// read. False: the read failed and nothing was written.
bool HandBack(void* switcher, int32_t ourIndex, int32_t priorIndex, int32_t& seen) {
    // The drill's one failed hide-time read goes through the real failure path, as the tick's does.
    const std::optional<int32_t> now =
        ue_wrap::umg::SwitcherIndex(D::TakeFailedHideRead() ? nullptr : switcher);
    if (!now) {
        // Dev red arm of the browser-state drill (a probe, exempt from RULE 2): the old hide, which went on
        // with -1 and wrote nothing.
        if (!D::Disabled(D::Fix::Hide)) return false;
        seen = -1;
        return true;
    }
    seen = *now;
    if (*now == ourIndex && priorIndex >= 0) SetPage(switcher, priorIndex);
    return true;
}

// The bound is off only in the drill's red arm for it (a probe, exempt from RULE 2).
bool BlindBoundOff() { return D::Disabled(D::Fix::Bound); }

}  // namespace

void PageOwner::ForgetMenu() {
    ourIndex_ = -1;
    shownPage_ = -1;
    shown_ = false;
    pending_ = nullptr;
    blind_ = 0;
    waitLogged_ = false;
}

PageOwner::ShowResult PageOwner::Show(void* switcher, bool built) {
    pending_ = nullptr;   // a show request outranks a hide still waiting for its read
    if (!switcher || !built || ourIndex_ < 0) return ShowResult::Already;
    if (shown_) {
        if (shownPage_ == ourIndex_) return ShowResult::Already;
        // A sibling replaces a sibling: the page to restore stays the one before all of us.
        SetPage(switcher, ourIndex_);
        shownPage_ = ourIndex_;
        UE_LOGI("%s: shown (index %d -> %d)", name_, prior_, ourIndex_);
        return ShowResult::Shown;
    }
    std::optional<int32_t> live = ue_wrap::umg::SwitcherIndex(switcher);
    // Dev probe seam (browser_state_drill; probes are exempt from RULE 2): one read that works but answers
    // our own page, which names no page to return to.
    if (D::TakeUnusablePriorRead()) live = ourIndex_;
    const int32_t prior = SafePrior(live, ourIndex_, prior_);
    // A screen never opens without a page it can hand back to: with none, Back would do nothing and the
    // reconcile would revive the screen every press. (Dev red arm of the drill: the old rule, which waited
    // only when the read itself failed.)
    const bool noWayBack = D::Disabled(D::Fix::Prior) ? (!live && prior_ < 0) : (prior < 0);
    if (noWayBack) {
        if (!waitLogged_)
            UE_LOGW("%s: show waits -- no page is known to return to (the switcher index %s)", name_,
                    live ? "read as our own page or a negative one" : "could not be read");
        waitLogged_ = true;
        return ShowResult::Wait;
    }
    waitLogged_ = false;
    prior_ = prior;
    // The screen stays attached for the menu's life: a switcher renders only its active child, so an
    // inactive child costs nothing, and only the index moves.
    SetPage(switcher, ourIndex_);
    shownPage_ = ourIndex_;
    shown_ = true;
    blind_ = 0;
    UE_LOGI("%s: shown (index %d -> %d)", name_, prior_, ourIndex_);
    return ShowResult::Shown;
}

PageOwner::HideResult PageOwner::Hide(void* switcher, const char* why) {
    if (!shown_) { pending_ = nullptr; return HideResult::WasClosed; }
    // Restored only if the index is still ours: the game's own sibling screens write this field to navigate,
    // and stomping a navigation the player just made would be worse than leaving it. Restoring the index is
    // the whole hand-back: whichever screen owned it observes its own index return and revives on its next
    // tick. A read that failed holds the screen shown and asks again next tick.
    int32_t seen = -1;
    if (!HandBack(switcher, shownPage_, prior_, seen)) {
        if (!pending_) UE_LOGW("%s: hide (%s) waits -- the switcher index could not be read", name_, why);
        pending_ = why;
        return HideResult::Held;
    }
    pending_ = nullptr;
    shown_ = false;
    blind_ = 0;
    UE_LOGI("%s: hidden (%s; index was %d, ours %d)", name_, why, seen, shownPage_);
    return HideResult::Closed;
}

PageOwner::Step PageOwner::Tick(void* switcher, bool built) {
    // A held hide asks again, and the tick does nothing else until it is answered.
    if (pending_) {
        if (!BlindBoundOff() && ++blind_ >= kMaxBlindTicks) {
            UE_LOGE("%s: the switcher index could not be read for %d ticks while a hide (%s) was held -- "
                    "giving the screen up as closed", name_, kMaxBlindTicks, pending_);
            pending_ = nullptr;
            shown_ = false;
            blind_ = 0;
            return Step::Closed;
        }
        return Hide(switcher, pending_) == HideResult::Held ? Step::Held : Step::Closed;
    }

    const int32_t target = shown_ ? shownPage_ : ourIndex_;
    const OnPage page = (built && target >= 0) ? OnOurPage(target) : OnPage::No;
    if (page != OnPage::Unknown) blind_ = 0;

    if (shown_ && page == OnPage::No) {
        shown_ = false;
        UE_LOGI("%s: the switcher moved off our index (%d != %d) -- treating as closed", name_,
                ActiveIndex().value_or(-1), shownPage_);
        return Step::Closed;
    }
    if (shown_ && page == OnPage::Unknown) {
        // A failed read is no evidence of a move: hold the state and read again next tick, for a bounded
        // time (kMaxBlindTicks says why).
        if (!BlindBoundOff() && ++blind_ >= kMaxBlindTicks) {
            UE_LOGE("%s: the switcher index could not be read for %d ticks -- giving the screen up as "
                    "closed", name_, kMaxBlindTicks);
            shown_ = false;
            blind_ = 0;
            return Step::Closed;
        }
        return Step::Live;
    }
    if (!shown_) {
        if (page != OnPage::Yes) return Step::Idle;
        shown_ = true;
        shownPage_ = ourIndex_;
        UE_LOGI("%s: live again (the switcher index returned to ours)", name_);
        return Step::Revived;
    }
    return Step::Live;
}

void PageOwner::Adopt(int32_t pageIndex) {
    ourIndex_ = pageIndex;
    shownPage_ = pageIndex;
    shown_ = true;
    blind_ = 0;
    UE_LOGI("%s: live again (index %d returned to ours)", name_, pageIndex);
}

}  // namespace ui::native_screen

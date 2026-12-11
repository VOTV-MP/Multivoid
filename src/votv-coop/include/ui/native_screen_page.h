// ui/native_screen_page.h -- who owns a native screen's page in the menu's switcher.
//
// The four screens that live in the menu's WidgetSwitcher (the server browser, the hosting window,
// its session-settings step and the two small input windows) each need the same state: whether the
// screen is up, the page it came from, a hide that could not read the switcher yet, and the rule that
// a failed read of the switcher's index is "no reading", not "the switcher moved". PageOwner is that
// state and rule, once. A screen holds one, and asks it to show, hide and reconcile; what the screen
// does AROUND those (its widgets, its fields, its intent) stays the screen's.
//
// Game thread only, like the switcher.

#pragma once

#include <atomic>
#include <cstdint>

namespace ui::native_screen {

class PageOwner {
public:
    // `name` prefixes every log line ("server_browser_native"): the lines the rig and the lab read.
    explicit PageOwner(const char* name) : name_(name) {}

    // How many ticks in a row a screen may run blind -- shown or hiding with no reading of the switcher's
    // index -- before it gives the latch up. 60 menu ticks is half a second at the menu's frame rate: a
    // transient fault clears in a tick or two, and a read that fails for half a second is the substrate
    // broken, where a screen that cannot be driven must not stay "open" (it blocks the MULTIPLAYER button
    // and makes every Open a no-op).
    static constexpr int kMaxBlindTicks = 60;

    // The page this screen was built at; -1 until built. Set by the build, cleared by ForgetMenu.
    void    SetOurIndex(int32_t index) { ourIndex_ = index; }
    int32_t OurIndex() const { return ourIndex_; }
    // The page the switcher returns to on a hide: the one it was on when the screen first showed.
    int32_t PriorIndex() const { return prior_; }
    bool    Shown() const { return shown_; }
    // A hide is waiting for the switcher index to read; the screen is still up.
    bool    Holding() const { return pending_ != nullptr; }

    // The menu instance changed: the page index died with it, the latch and a held hide with it. The prior
    // index survives, since it names a page of the game's own.
    void ForgetMenu();

    // Shows the screen on its page. Already: nothing to do (shown there, or not buildable). Wait: no usable page
    // is known to return to (the index could not be read, or read as our own page or a negative one), so the
    // page was NOT written; the caller keeps its open intent (KeepIntent) and asks again next tick, since a
    // screen opened with no way back strands the player.
    // `built` is whether the screen's widget tree exists. A screen that moves between pages (the input
    // windows) calls SetOurIndex first; it is shown on the new page and the prior index is unchanged.
    enum class ShowResult { Shown, Already, Wait };
    ShowResult Show(void* switcher, bool built);

    // Hides the screen and hands the switcher back to the prior page, only if it is still on ours. Held: the
    // index could not be read, so the screen stays up and Tick asks again (closing on its own page would have
    // the next reconcile revive it). A later Show cancels a held hide.
    enum class HideResult { Closed, Held, WasClosed };
    HideResult Hide(void* switcher, const char* why);

    // One reconcile per menu tick, after the screen consumed its intents. Idle: not ours, nothing to do.
    // Live: up, carry on. Revived: the switcher came back to our page while we were down. Closed: it left our
    // page (or a held hide finished, or the blind bound gave the latch up): do the screen's close work.
    // Held: a hide is still waiting; the tick does nothing else.
    enum class Step { Idle, Live, Revived, Closed, Held };
    Step Tick(void* switcher, bool built);

    // A screen that found the switcher on one of its pages by itself (the input windows pick among three)
    // takes that page and the latch, as a revive.
    void Adopt(int32_t pageIndex);

private:
    const char* name_;
    int32_t     ourIndex_  = -1;
    int32_t     shownPage_ = -1;      // the page written while shown; ourIndex_ for all but the input windows
    int32_t     prior_     = -1;
    bool        shown_     = false;
    const char* pending_   = nullptr; // a hide's reason, while its index read keeps failing
    int         blind_     = 0;       // consecutive ticks without a reading while it mattered
    bool        waitLogged_ = false;
};

// Puts a kept open intent back after a Wait or a held close, only if nothing newer took its slot meanwhile
// (an empty slot reads `none`): a newer request from another thread is never overwritten. The kept intent
// keeps its own timestamp, which still bounds it.
template <class T>
bool KeepIntent(std::atomic<T>& slot, T want, T none) {
    T expected = none;
    return slot.compare_exchange_strong(expected, want, std::memory_order_relaxed);
}

}  // namespace ui::native_screen

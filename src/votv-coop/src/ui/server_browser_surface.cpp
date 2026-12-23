// ui/server_browser_surface.cpp -- see ui/server_browser_surface.h.

#include "ui/server_browser_surface.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/session/session_manager.h"  // RefreshLatestVersion -- the update check's ONE trigger
#include "coop/thanks/thanks_list.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"       // ForceGarbageCollection -- the dev autoopen's gap
#include "ui/server_browser_native.h"   // the UMG screen
#include "ui/server_browser_selftest.h" // the dev phase machine the autoopen arms; ships dark

namespace ui::server_browser_surface {
namespace {

// How long the dev autoopen waits after the screen is built before it shows it: long enough for the forced collection to
// run and for an unreferenced tree to be collected. About 60 menu ticks is half a second at this menu's frame rate; the
// browser scenario budgets 140.
constexpr int kAutoOpenDelayTicks = 60;
int g_autoOpenIn = 0;
int g_autoOpenFor = 0;   // the build count the countdown was started for

bool AutoOpenArmed() {
    static const bool s =
        coop::config::ResolveFlag(::coop::config_registry::rows::browser_autoopen);
    return s;
}

}  // namespace

void Open() {
    // THE UPDATE CHECK LIVES HERE, and that placement is a privacy fix, not a convenience.
    // /v1/latest used to fire at boot and again on every main-menu entrance, so the master learned
    // the player's source IP at game launch -- before any multiplayer decision existed, and while
    // the host window's LAN ONLY row promised them, in so many words, that nothing contacts a
    // Multivoid server. Opening the browser IS a request to talk to the master, the same trigger
    // /v1/lobbies already has one call down, and everything else the mod sends is downstream of an
    // action: Host, the visibility tick, clicking a server. So the rule is that unasked lanes do
    // not fire.
    //
    // Deliberately at the door rather than inside the screen: this is the one place that knows a browser is being opened.
    coop::session_manager::RefreshLatestVersion();
    // The thanks list rides the same request for the same reason: the master holds the copy a
    // name can be added to or taken out of without a release. A player who hid the list is shown
    // none, and nothing else reads it, so none is asked for.
    if (!coop::config::ResolveFlag(::coop::config_registry::rows::ui_hide_thanks))
        coop::thanks_list::RefreshFromMaster();

    ui::server_browser_native::Open();
}

bool IsOpen() {
    return ui::server_browser_native::IsOpen();
}

void OnMenuTick() {
    if (!AutoOpenArmed()) return;
    const int builds = ui::server_browser_native::BuildCount();
    if (builds > 0 && builds != g_autoOpenFor) {
        // The autoopen does not open on the build tick: opening in the same tick took a path no player can take and hid
        // the lazily-attached tree's collection for days, since opening immediately left no gap for GC. The dev path
        // walks the same shape a person does: build, force a collection, let ticks pass, then open.
        g_autoOpenFor = builds;
        UE_LOGW("server_browser_surface: [dev] browser_autoopen=1 -- forcing a GC and "
                "opening in %d ticks, so the lab walks the same build-then-click gap a "
                "player does", kAutoOpenDelayTicks);
        ue_wrap::engine::ForceGarbageCollection();
        g_autoOpenIn = kAutoOpenDelayTicks;
    }
    if (g_autoOpenIn > 0 && --g_autoOpenIn == 0) {
        // Through the door, as the Join a game button opens it: the requests that ride an open (the update check, the
        // thanks list) are then part of the lab's run too.
        Open();
        if (coop::config::ResolveFlag(::coop::config_registry::rows::browser_selftest)) ui::server_browser_selftest::Arm();
    }
}

}  // namespace ui::server_browser_surface

// ui/server_browser_surface.cpp -- see ui/server_browser_surface.h.

#include "ui/server_browser_surface.h"

#include "coop/session/session_manager.h"  // RefreshLatestVersion -- the update check's ONE trigger
#include "coop/thanks/thanks_list.h"
#include "ui/server_browser_native.h"   // the UMG screen

namespace ui::server_browser_surface {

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
    // name can be added to or taken out of without a release.
    coop::thanks_list::RefreshFromMaster();

    ui::server_browser_native::Open();
}

bool IsOpen() {
    return ui::server_browser_native::IsOpen();
}

}  // namespace ui::server_browser_surface

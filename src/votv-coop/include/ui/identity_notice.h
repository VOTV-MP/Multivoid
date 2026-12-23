// ui/identity_notice.h -- the player is told, on the menu, that this run's player key will not be there
// next time: the stored one could not be read, or a new one could not be saved
// (coop/net/peer_identity.h LocalKeyHealth).

#pragma once

#include "coop/net/peer_identity.h"

namespace ui::identity_notice {

// Once, at boot, after the key's load. `unsaved` picks the second case; `where` names what failed: a
// folder, this account's own key file, or another game's turn over the key. Any thread: the dialog is
// opened by a game-thread task, behind the interface language's own.
void Tell(bool unsaved, coop::net::peer_identity::KeyPlace where);

}  // namespace ui::identity_notice

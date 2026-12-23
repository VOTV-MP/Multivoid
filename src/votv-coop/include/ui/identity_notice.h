// ui/identity_notice.h -- the player is told, on the menu, that this run's player key is a temporary one
// because the stored one could not be read (coop/net/peer_identity.h LocalKeyUnread).

#pragma once

namespace ui::identity_notice {

// Once, at boot, after the key's load. Any thread: the dialog is opened by a game-thread task, behind
// the interface language's own.
void Tell();

}  // namespace ui::identity_notice

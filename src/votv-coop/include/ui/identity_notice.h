// ui/identity_notice.h -- the player is told, on the menu, that this run's player key will not be there
// next time: the stored one could not be read, or a new one could not be saved
// (coop/net/peer_identity.h LocalKeyHealth).

#pragma once

namespace ui::identity_notice {

// Once, at boot, after the key's load. `unsaved` picks the second case; `inModFolder` names the mod's
// own folder as the one that failed instead of SaveGames\multivoid. Any thread: the dialog is opened
// by a game-thread task, behind the interface language's own.
void Tell(bool unsaved, bool inModFolder);

}  // namespace ui::identity_notice

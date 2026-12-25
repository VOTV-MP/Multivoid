// coop/player_data/player_data_dir.h -- where the mod keeps what has to outlive its own folder, which a
// mod manager empties at every update: `multivoid` in the game's SaveGames. The folder is settled on the
// boot thread before the first setting is read (coop/player_data/folder_settle.h), since the mod's
// settings stand in it, and published here for any thread. No engine call and no setting is read here:
// the caller names the folder, since this stands in the net library, under the identity that reads it.

#pragma once

#include <string>

namespace coop::player_data {

// The folder's name under SaveGames.
inline constexpr const wchar_t* kFolderName = L"multivoid";

enum class State {
    Ready,     // the folder exists
    Unusable,  // none could be named, or it cannot be made: nothing of the player's is written there
};

// Publishes the folder, once: `dir`, created when absent, "" when none could be named. `ownOnly` says that it is a
// second player's on this PC, named by a launch parameter. The first call stands.
void Publish(const std::wstring& dir, bool ownOnly = false);

// Any thread. A second player starts with what stands in this folder and nothing else: the key, the settings and the
// inventories an older build left in the mod's folder are the PC's usual player's, and are neither taken nor removed.
bool OwnOnly();

// Any thread. `out` is written only on Ready: the folder, without a trailing separator. Unusable before
// Publish.
State Root(std::wstring& out);

}  // namespace coop::player_data

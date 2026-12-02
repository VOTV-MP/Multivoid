// coop/dev/rig_asset_folder.h -- the rig's one asset folder, for every drill that reads the game's asset folder (the media
// device drill, the printer drill). The folder is the row rig_asset_folder (env VOTVCOOP_RIG_ASSET_FOLDER), the SAME path on
// every peer; the player's own folder (%LOCALAPPDATA%\VotV\Assets) is never read or written by a drill.

#pragma once

#include <string>

namespace coop::dev::rig_asset_folder {

// Allows the game's Custom Content rule in this process (never saved) and points mainGamemode_C.assetFolder at the row's
// folder, written as the game writes a path (back slashes, none at the end). `folderOut` receives that folder on success.
// Returns nullptr on success, else the text of the INVALID verdict (a static string). Game thread, once the world is up.
const char* Point(std::string* folderOut);

}  // namespace coop::dev::rig_asset_folder

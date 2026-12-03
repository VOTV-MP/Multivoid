// coop/dev/rig_asset_folder.h -- the rig's one asset folder, for every drill that reads the game's asset folder (the media
// device drill, the printer drill). The folder is the row rig_asset_folder (env VOTVCOOP_RIG_ASSET_FOLDER), the SAME path on
// every peer; the player's own folder (%LOCALAPPDATA%\VotV\Assets) is never read or written by a drill.
//
// The game reads its folder from the player's settings save in mainGamemode_C::ReceiveBeginPlay, so the folder is written
// there too: a script-gate POST on that body sets mainGamemode_C.assetFolder to the row's folder, in every world a peer
// loads, before anything of a session runs (a join's connect replay hashes the printer's model at world-ready).

#pragma once

#include <string>

namespace coop::dev::rig_asset_folder {

// The frame tail's entry (harness::pump::TickFrameTail): one latched read when the row is unset. With the row set it holds
// the script gate for the process and watches the gamemode's begin play, so the folder is written in the menu's world and in
// every world after. Game thread.
void Tick();

// Allows the game's Custom Content rule in this process (never saved) and checks that mainGamemode_C.assetFolder holds the
// row's folder, written as the game writes a path (back slashes, none at the end). `folderOut` receives that folder on
// success. Returns true on success, else false with the text of the INVALID verdict in `whyOut`, which names the value the
// game holds. Game thread, once the world is up.
bool Check(std::string* folderOut, std::string* whyOut);

}  // namespace coop::dev::rig_asset_folder

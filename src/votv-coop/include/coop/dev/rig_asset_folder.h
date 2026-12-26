// coop/dev/rig_asset_folder.h -- the rig's one asset folder, for every drill that reads the game's asset folder (the media
// device drill, the printer drill). The folder is the row rig_asset_folder (env VOTVCOOP_RIG_ASSET_FOLDER), the same path on
// every peer (the media device drill's missing arm alone gives each its own); the player's own folder
// (%LOCALAPPDATA%\VotV\Assets) is never read or written by a drill.
//
// The game copies its folder from the player's settings save into mainGamemode_C.assetFolder at two places: the gamemode's
// begin play and lib_C::setSettings, which re-applies every setting after it (a joiner's world among others). A script-gate
// POST on each writes the row's folder over that copy, in every world a peer loads, and the gamemode already up when the
// watches go live is written then; all before anything of a session runs (a join's connect replay hashes the printer's model
// at world-ready). The save is never written: the game saves it all through play, to the player's own data.sav.

#pragma once

#include <string>

namespace coop::dev::rig_asset_folder {

// The frame tail's entry (harness::pump::TickFrameTail): one latched read when the row is unset. With the row set it holds
// the script gate for the process and watches the game's two writers, so the folder is written in every world loaded after;
// the gamemode already up when the watches went live (a host's first frame tail runs after its game world) is written once at
// that moment. Game thread.
void Tick();

// The game's Custom Content rule in force here (the process copy, ue_wrap/world/game_rules): print, a printed object's load,
// a radio's openLink, a flag's and a frame's own paint refuse without it. It comes from the host's save, which every boot puts
// in force on the host and on a joiner alike, each life again: a rig host starts its New Game with new_game_rules=customContent=1.
// 1 on, 0 off, -1 when unread. Game thread.
int CustomContentRule();

// Checks that the game's Custom Content rule is on (the host's save carries it to every peer: new_game_rules=customContent=1
// on a rig host) and that mainGamemode_C.assetFolder holds the row's folder, written as the game writes a path (back
// slashes, none at the end). `folderOut` receives that folder on
// success. Returns true on success, else false with the text of the INVALID verdict in `whyOut`, which names the value the
// game holds. Game thread, once the world is up.
bool Check(std::string* folderOut, std::string* whyOut);

}  // namespace coop::dev::rig_asset_folder

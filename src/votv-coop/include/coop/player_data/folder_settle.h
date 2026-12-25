// coop/player_data/folder_settle.h -- which folder is the player data folder, decided on the boot thread
// with nothing of the engine or the settings to ask: the environment variable VOTVCOOP_PLAYER_DATA_DIR
// (the rig gives each peer its own, so two games on one PC are two players), else
// `VotV\Saved\SaveGames\multivoid` under the known folder of local application data, where the engine
// keeps the saves; the game's launch parameter `-multivoid-player=<name>` takes the folder `player-<name>`
// in it, so a second game on one PC is a second player, and a mod manager can carry it. The engine
// names SaveGames on the game thread only, long after the first setting is read, so its answer is
// compared with the computed one when it comes. A [dev] variable,
// VOTVCOOP_LOCALAPPDATA_DRILL, replaces the known folder's base, so a drill runs the whole default rule
// on a scratch folder.

#pragma once

#include <string>
#include <string_view>

namespace coop::player_data {

// The name in `-multivoid-player=<name>` of a command line, "" when there is none or it is no name: 1 to 16 Latin letters
// and digits, a quoted value judged whole. `refused` says that the parameter stands there without a good name.
std::wstring PlayerNameIn(std::wstring_view commandLine, bool& refused);

// The default rule's folder, whatever the variable says: "" when local application data cannot be named.
std::wstring ComputedFolder();

// Publishes the folder (coop/player_data/player_data_dir.h). Once, on the boot thread, before the first
// setting is read. A data drill (VOTVCOOP_DATA_DRILL) that names neither variable gets no folder.
void SettleFolder();

// The computed folder beside the engine's, when the engine answered (`engineSaveGamesDir` with its
// trailing separator; "" when it did not): one line each, and a warning when they differ (-userdir,
// -saveddirsuffix). The data stays where it was settled.
void CompareWithEngine(const std::wstring& engineSaveGamesDir);

}  // namespace coop::player_data

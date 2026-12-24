// coop/player_data/folder_settle.h -- which folder is the player data folder, decided on the boot thread
// with nothing of the engine or the settings to ask: the environment variable VOTVCOOP_PLAYER_DATA_DIR
// (the rig gives each peer its own, so two games on one PC are two players), else
// `VotV\Saved\SaveGames\multivoid` under the known folder of local application data, where the engine
// keeps the saves. The engine names SaveGames on the game thread only, long after the first setting is
// read, so its answer is compared with the computed one when it comes. A [dev] variable,
// VOTVCOOP_LOCALAPPDATA_DRILL, replaces the known folder's base, so a drill runs the whole default rule
// on a scratch folder.

#pragma once

#include <string>

namespace coop::player_data {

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

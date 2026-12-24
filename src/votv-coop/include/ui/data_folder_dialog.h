// ui/data_folder_dialog.h -- what the player is told and asked at the main menu about where his settings, bans
// and rights live (coop/player_data/data_home).
//
// In this order, each once per run of the game: the data folder cannot be used, or can be read and not written;
// what was taken over is gone from it, a question, asked again at the next main menu when the answer could not
// be saved; this install had others, which are not in use; and last the
// question about a server folder's rights (ui/rights_seal_dialog). The dialog kit shows one at a time in the
// order they are opened, so those of ours opened before the first main-menu tick (the game build popup, the
// settings check) stand in front. One that a level travel took is opened again at the next main-menu tick.

#pragma once

namespace ui::data_folder_dialog {

// Subscribes to the main menu's tick. Once, from the harness, at boot, after the settings check's.
void Init();

// For a drill, game thread: a main-menu tick has looked at everything that was due, so what was to open has opened.
bool Looked();

}  // namespace ui::data_folder_dialog

// coop/dev/skins_screen_drill_detail.h -- what the drills of the Skins screen (skins_screen_drill, skins_convert_drill)
// share: presses of the screen and reads of what it shows (skins_screen_drill_press.cpp), and the files and settings a
// run stands on (skins_screen_drill_setup.cpp). A wait or a press that cannot go on says the verdict and answers false.
// data_place_drill shares the waits, the press of any widget and of a dialog's button, FileWindow and Shot.
// Called on the drill's own thread unless marked game thread.

#pragma once

#include "ui/native_dialog.h"
#include "ui/skins_screen/skins_screen.h"

#include <windows.h>

#include <filesystem>
#include <functional>
#include <string>

namespace coop::dev::skins_screen_drill::detail {

inline constexpr const char* kBackupSkin = "kerfur_maid";   // a shipped skin that is not the pick a drill starts with

std::wstring Wide(const std::string& utf8);

// `fn` on the game thread, waited for. A task that faulted says INVALID, and false: what it was to read stays unread.
bool OnGame(const std::function<void()>& fn);
// Two round trips: whatever was posted to the game thread before this call has run when it returns.
void Drain();
// `pred` on the game thread until it holds; past `seconds` the drill says INVALID.
bool WaitFor(const char* what, int seconds, const std::function<bool()>& pred);
bool AllRead();       // the skin folder is read and every file judged (game thread)
bool Walk();          // the folder read again, and whoever listens told
bool MenuTicked();    // main menu ticks have passed, by which a message posted before this call has been taken in

// Posted presses, to the end of the click's handling.
bool Press(ui::skins_screen::dev::Part part, const char* what);
bool PressTile(const std::string& key);
bool PressWidget(const char* what, const std::function<void*()>& widgetOf);   // any widget, asked for on the game thread
bool Answer(ui::native_dialog::Role role, const char* what);   // a button of the dialog up; ends when it is gone
HWND FileWindow();   // Windows' own window for files or a folder, owned by the game's; null when none stands. Any thread.

// What the screen shows. Game thread.
bool PartShown(ui::skins_screen::dev::Part part);
std::string KeyOfLabel(const std::string& label);   // of the listed tile so labelled, empty for none
std::string KeyOfFile(const std::string& leaf);     // of the listed tile of that file, empty for none
bool Listed(const std::string& key);
bool Drawn(const std::string& key, bool* worn = nullptr);   // the tile is drawn with its label
bool MarkedOnly(const std::string& key);   // exactly that tile is marked worn, in the list and on its tile
std::string EntryFault(void* menu);        // why the menu line is not as it must be, empty when it is
std::string TilesFault();                  // why the list is not every skin under its group, empty when it is

// ---- what a run stands on ----

std::filesystem::path SkinsDir();                                            // the player's skins folder
bool Write(const std::filesystem::path& p, const void* data, size_t size);
void TakeOut();   // the drills' files in the skins folder are removed
// The formula model in two files, as a model with its pictures beside it, in a folder of this process's own.
bool WriteModel(std::filesystem::path& dir, std::filesystem::path& model);
void RemoveModels(const std::filesystem::path& dir);                         // the folder and every file in it

void* MainMenu();     // game thread
bool MainMenuUp();    // the main menu stands, with the mod's line in it and nothing over it. Game thread.
void Shot(const std::string& name, DWORD holdMs);   // `rig: SHOT <name>`, then the rig's time to capture it

// A shipped pick and backup for the run, the player's own kept, and the files a cut run left taken out. A saved pick
// that is one of those is kept as the stock body. False when the settings could not be read, with nothing changed; true
// from there on, so that Restore sets them back.
bool Stage();
void Restore(bool language);   // the language too, for a run that changed it

}  // namespace coop::dev::skins_screen_drill::detail

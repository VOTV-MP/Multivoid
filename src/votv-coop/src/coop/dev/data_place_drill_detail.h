// coop/dev/data_place_drill_detail.h -- what the arms of the drill of the chosen folder share: its presses of the
// settings rows and the window and its reads of what they show (data_place_drill_press.cpp). A wait or a press that
// cannot go on says the verdict and answers false. The posted press itself and the game-thread waits are
// coop/dev/skins_screen_drill_detail.h's. Called on the drill's own thread unless marked game thread.

#pragma once

#include "skins_screen_drill_detail.h"  // OnGame, WaitFor, MenuTicked, PressWidget, Answer, Shot (src-local)

#include "ui/data_place_window.h"

#include <filesystem>
#include <functional>
#include <string>

namespace coop::dev::data_place_drill::detail {

namespace SK = coop::dev::skins_screen_drill::detail;

using Part = void* ui::data_place_window::Parts::*;

inline constexpr const char* kFiles = "place_files";             // the rows' identifiers in the settings table
inline constexpr const char* kDownloaded = "place_downloaded";

// `fault` on the game thread; empty holds, anything else is the FAIL.
bool Check(const std::function<std::string()>& fault);

bool OpenSettings();                          // the menu's Settings pressed, our page up with the folder rows built
bool OpenWindow(const char* ident);           // the row's "Change..." pressed, the window up
bool PressPart(Part part, const char* what);  // a button of the window
bool Type(const std::wstring& text);          // the window's field, as a typed text reaches it
bool WindowGone();                            // waits for the window to close
bool Browse(const std::filesystem::path& folder);  // "Browse...", Windows' own window, the folder named there and taken

// What is shown. Game thread.
std::wstring LineText(void* textBlock);       // "" when collapsed or unread
std::wstring RowValue(const char* ident);
std::wstring Description(const char* ident);
std::wstring Said(const char* format, const std::wstring& folder);  // a sentence of the catalogue with one folder

bool Order(const std::wstring& typed, const std::wstring& folder);  // the player's files or a download folder, typed and pressed

// ---- the launches (data_place_drill_launch.cpp); `root` is the run's scratch folder ----

bool Move(const std::filesystem::path& root);
bool Moved(const std::filesystem::path& root);
bool Lost(const std::filesystem::path& root);
bool LostWorld(const std::filesystem::path& root);
bool Back(const std::filesystem::path& root);

}  // namespace coop::dev::data_place_drill::detail

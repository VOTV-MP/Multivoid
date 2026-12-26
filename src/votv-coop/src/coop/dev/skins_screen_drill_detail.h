// coop/dev/skins_screen_drill_detail.h -- what the Skins screen drill's arms (skins_screen_drill.cpp) use to press the
// screen and to read what it shows (skins_screen_drill_press.cpp). A wait or a press that cannot go on says the verdict
// and answers false. Called on the drill's own thread unless marked game thread.

#pragma once

#include "ui/native_dialog.h"
#include "ui/skins_screen/skins_screen.h"

#include <functional>
#include <string>

namespace coop::dev::skins_screen_drill::detail {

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
bool Answer(ui::native_dialog::Role role, const char* what);   // a button of the dialog up; ends when it is gone

// What the screen shows. Game thread.
bool PartShown(ui::skins_screen::dev::Part part);
std::string KeyOfLabel(const std::string& label);   // of the listed tile so labelled, empty for none
std::string KeyOfFile(const std::string& leaf);     // of the listed tile of that file, empty for none
bool Listed(const std::string& key);
bool Drawn(const std::string& key, bool* worn = nullptr);   // the tile is drawn with its label
bool MarkedOnly(const std::string& key);   // exactly that tile is marked worn, in the list and on its tile
std::string EntryFault(void* menu);        // why the menu line is not as it must be, empty when it is
std::string TilesFault();                  // why the list is not every skin under its group, empty when it is

}  // namespace coop::dev::skins_screen_drill::detail

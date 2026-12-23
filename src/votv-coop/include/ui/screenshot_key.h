// ui/screenshot_key.h -- the screenshot key (F12 unless the player gave another, ui/mod_keys): the window's filter
// shows it every message and it takes none, so the game gets the key too. A press saves a picture of the window and the
// feed says where. The picture itself is the harness's, which is above this module, so boot hands it in.

#pragma once

#include <cstdint>
#include <string>

namespace ui::screenshot_key {

// Takes a picture of the game's window on a thread of its own, one at a time. `done` is called on that thread: whether the
// file was written, and its path from the game's folder. False when no picture was started.
using Done = void (*)(bool ok, const std::wstring& file);
using Shooter = bool (*)(Done done);
// Once at boot, before the window filter is set.
void SetShooter(Shooter shooter);

// Every message of the game's window, on the window procedure's thread.
void OnWindowMessage(unsigned msg, uintptr_t wParam, intptr_t lParam);

// For the drill. Game thread.
struct Shots {
    unsigned     asked = 0;    // presses a picture was started for
    unsigned     refused = 0;  // presses typed into a field, or with a picture still being taken
    unsigned     saved = 0;
    unsigned     failed = 0;
    std::wstring file;         // the last saved picture, from the game's folder
    std::string  line;         // the last line the feed was told
};
Shots Seen();

}  // namespace ui::screenshot_key

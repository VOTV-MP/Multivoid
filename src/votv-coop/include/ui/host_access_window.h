// ui/host_access_window.h -- the window a host changes the running game's password in: one masked box holding the live
// value, a Show button of its own, then Back or Save. Save hands a changed text to coop::host_access and, when the running
// game took it, writes the net.lobby_password row, so the next hosting starts with it. An empty box asks nobody. It is a
// modal over the menu in the dialogs' frame. Enter in the box leaves it and saves nothing; Escape in the box leaves it,
// then Back. A level travel or the menu going takes the window with its surface; the owner closes it with its page and at
// the session's end. A click in the window is ignored unless its press began at least the system's double-click time after
// the window showed. No log line holds the password or its length. Game thread.

#pragma once

#include <cstdint>
#include <string>

namespace ui::host_access_window {

// Told after a Save that the running game took: `removed` when the password is now empty, `kept` when the settings file
// holds it for the next hosting. The window is closed by then.
using SavedFn = void (*)(bool removed, bool kept);

// Builds the window from the live value and shows it over the menu. A no-op while it is open, and while this machine
// hosts no running game.
void Open(SavedFn saved);
// Takes it down, `why` named in the log. A no-op while it is closed.
void Close(const char* why);

// [dev] What a drill of the Players page reads of the open window and drives. Game thread.
struct DevParts {
    void*       box = nullptr;          // the field's outermost widget, to press
    void*       showButton = nullptr;   // Show or Hide, beside the box
    void*       saveButton = nullptr;
    void*       backButton = nullptr;
    bool        masked = true;          // the box hides what it holds
    bool        boxFocused = false;
    std::string text;                   // what the box holds, UTF-8
    bool        takesClicks = false;    // a click whose press begins now would answer
    uint32_t    shownMs = 0;            // GetTickCount() right after the window showed
};
bool DevRead(DevParts& out);   // false while the window is closed

}  // namespace ui::host_access_window

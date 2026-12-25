// ui/chat/chat_editor.h -- the window that arranges the chat's channels, opened from the game's Settings (Multiplayer:
// Co-op rules, Set up...): a row per channel, under them what the table does in words and a picture of the chat it gives.
// It edits a copy: Done hands the table to the caller, Cancel and Escape drop it. Done over another own table, from
// a window opened on a preset, asks first; the window is down while it asks. A level travel or the menu going takes the
// window, and the edit, with its surface. Game thread.

#pragma once

#include "coop/comms/chat_channels.h"
#include "ui/chat/chat_editor_parts.h"

#include <optional>

namespace ui::chat_editor {

struct Start {
    coop::chat_channels::Table table;                   // the rows the window opens on
    bool onPreset = false;                              // the choice shown on the page is a preset, not Your own
    std::optional<coop::chat_channels::Table> own;      // the host's own table now: the page's held one, else the file's
    // Takes the finished table, once the window is gone.
    void (*done)(const coop::chat_channels::Table&) = nullptr;
};

// Builds the window and shows it over the menu. A no-op while it is open.
void Open(const Start& start);
// The window and its question go, the edit with them, `why` named in the log. A no-op while neither is up.
void Close(const char* why);

// [dev] What a drill reads of the open window (coop/dev/mod_settings_drill). Game thread.
bool DevRead(DevParts& out);             // false while the window is closed
void DevCheckOff(bool off);              // the drill's red: Done works on a table the check refuses

}  // namespace ui::chat_editor

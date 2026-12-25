// ui/world_rules_window.h -- "Rules of this world": the window the pause menu's Players page opens for every player. On the
// left the co-op rules (the host's replicated server settings, in the Settings section's order and words) and under them a
// line for the chat's channels; on the right the
// game's own world rules, shown by the game's own list with its controls disabled, the mode, and which rules differ from the
// game's defaults. Hovering a line of either says what it does in the strip under the list. It reads and writes nothing.
// The co-op values and the chat's line follow the host's changes while the window is open; the world rules are read once each time it opens,
// since nothing changes them in a running world. Game thread.

#pragma once

#include <vector>

namespace coop::config_registry { struct Row; }

namespace ui::world_rules_window {

// Once, at boot: the window follows the server settings.
void Install();

// Builds the window and shows it over the menu. A no-op while it is open, or with no session.
void Open();
// Takes it down, `why` named in the log. A no-op while it is closed.
void Close(const char* why);

// ---- [dev] what the window's drill reads (coop/dev/world_rules_drill.h) ----

// The window's parts while it is open. The surface keeps them alive; closing forgets them.
struct Parts {
    void* back = nullptr;         // the Back button
    void* note = nullptr;         // who changes the co-op rules
    void* waiting = nullptr;      // a guest's line before the host's settings arrived
    void* coopBox = nullptr;      // the co-op lines' box, collapsed while waiting
    void* mode = nullptr;         // the mode and who changes the world rules
    void* changed = nullptr;      // which rules differ from the game's defaults
    void* description = nullptr;  // the text of the strip under the list
    void* strip = nullptr;        // the strip's box, as high as the longest of those texts
    void* listBox = nullptr;      // the list's box, whose height follows the screen's
    void* list = nullptr;         // the game's ui_gameRulesList_C
};
// Null while the window is closed.
const Parts* DevParts();

// One co-op line: the setting it shows and its widgets.
struct CoopLine {
    const coop::config_registry::Row* row = nullptr;
    void* box = nullptr;     // the whole line; collapsed when the host sent no value for it
    void* button = nullptr;
    void* label = nullptr;
    void* value = nullptr;
};
const std::vector<CoopLine>& DevCoopLines();
// The chat's line, which is no setting (its `row` is null); null while the window is closed.
const CoopLine* DevChatLine();

// The drill's reds, each a switch on one production path (probes are exempt from RULE 2): the list is not loaded with
// the running rules; the changed line compares the running rules with themselves.
void DevSkipLoad(bool on);
void DevCompareWithItself(bool on);
// While on, a guest's window is as before the host's settings arrived: it says that it waits. Taking it off shows nothing by
// itself; the next of the host's rows to arrive does, as the first ones do for a guest who opens the window that early.
void DevHoldBack(bool on);

}  // namespace ui::world_rules_window

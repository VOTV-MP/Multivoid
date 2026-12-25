// ui/chat/chat_bar.h -- the typing bar in the game's own widgets: a text field with, left of it, who will hear the line,
// and right of it the emoji button; the suggestions and the emoji grid under them. While it shows it owns the keyboard and
// the cursor, and the chat's history stands open above it. Enter sends the line (one that begins with `/` as a command) and
// closes; Escape closes without sending. When the host changes the chat so that the line would now go elsewhere, the first
// Enter only says so and keeps the bar. With tabs, their strip stands over the history (ui/chat/chat_tab_strip), a click
// opens one, and Tab on an empty line opens the next.

#pragma once

#include <string>

namespace ui::chat_bar {

// Open and Close only take the state and post the work to the game thread, so a window message may call them.
void Open();
void Close();
bool IsOpen();

// Closes the bar once the pause menu is up, whose state has no event, and follows the chat's table while it is up.
// Every game tick; while shut and the table stands, two atomic loads: whether it is up, and the table's revision for
// the tabs.
void Tick();

// Dev (the chat drill's complete arm): what the bar shows now. `fieldActive` is true while the field holds the keyboard,
// `tabsHandled` counts the Tabs the bar has taken and `applied` the candidates inserted (by Tab or by a pick), `line` is
// the field's text, `label` the words before it (empty while `labelShown` is false) and `unconfirmed` whether the next
// Enter only says that the chat changed. Game thread.
struct DrillView {
    bool fieldActive = false;
    unsigned tabsHandled = 0;
    unsigned applied = 0;
    char line[204] = {};
    std::string label;
    bool labelShown = false;
    bool unconfirmed = false;
};
DrillView ReadForDrill();

// Dev: pick candidate `index` of the list the panel shows, through the function a click on it calls. Posted.
void PickForDrill(int index);

// Dev (the chat drill's native arm): a pick in the emoji grid, through the function a click on one calls (posted); the
// emoji button, null while the bar is shut; the release the screen gives a surface it drops, called directly; and the
// releases so far, that one and the screen's own. Game thread but the first.
void PickEmojiForDrill(const std::string& name);
void* EmojiButtonForDrill();
void ReleaseForDrill();
unsigned ReleasesForDrill();

}  // namespace ui::chat_bar

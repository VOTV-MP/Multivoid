// ui/chat/chat_bar.h -- the typing bar in the game's own widgets: a text field with the emoji button, the suggestions and
// the emoji grid under it. While it shows it owns the keyboard and the cursor, and the chat's history stands open above it.
// Enter sends the line (one that begins with `/` as a command) and closes; Escape closes without sending.

#pragma once

#include <string>

namespace ui::chat_bar {

// Open and Close only take the state and post the work to the game thread, so a window message may call them.
void Open();
void Close();
bool IsOpen();

// Closes the bar once the pause menu is up, whose state has no event. Every game tick; one atomic load while shut.
void Tick();

// Dev (the chat drill's complete arm): what the bar shows now. `fieldActive` is true while the field holds the keyboard,
// `tabsHandled` counts the Tabs the bar has taken and `applied` the candidates inserted (by Tab or by a pick), `line` is
// the field's text. Game thread.
struct DrillView {
    bool fieldActive = false;
    unsigned tabsHandled = 0;
    unsigned applied = 0;
    char line[204] = {};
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

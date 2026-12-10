// ui/chat_input.h -- the T-chat input bar (render thread, ImGui).
//
// T (during a coop session, no other surface capturing) opens the bar
// (imgui_overlay's WndProc edge); typing goes to ImGui only (CaptureActive
// swallows game input while open). Enter sends via coop::chat_sync::QueueSend
// (a line that begins with `/` goes to coop::command_sync::Submit instead, as
// a command) and closes; ESC closes WITHOUT sending and falls through to the game (the
// pause menu opens normally; the key is not swallowed). While the line begins with `/`, a popup
// under the field lists the commands, sub-verbs, players and setting keys the text so far can
// continue with; Tab inserts one (and cycles), Up/Down choose, a click picks.

#pragma once

namespace ui::chat_input {

bool IsOpen();
void Open();
void Close();

// Draw the input bar (bottom-left, above the chat feed). Call only while
// IsOpen() from the per-frame ImGui pass.
void Render();

// Dev (the chat drill's complete arm): what the bar showed as of its last frame, read from any
// thread. `fieldActive` is true while the field holds the keyboard and false once the bar closes,
// `tabsHandled` counts the Tabs the field's completion callback has taken and `applied` the candidates
// inserted (by Tab or by a pick), both as of the frame that produced `line`, the field's text. Kept
// only while the chat drill's complete arm runs.
struct DrillView {
    bool fieldActive = false;
    unsigned tabsHandled = 0;
    unsigned applied = 0;
    char line[204] = {};
};
DrillView ReadForDrill();

// Dev: ask the next frame to pick candidate `index` of the list the popup shows, through the function a
// click on it calls.
void PickForDrill(int index);

}  // namespace ui::chat_input

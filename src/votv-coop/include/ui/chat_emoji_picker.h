// ui/chat_emoji_picker.h -- the emoji picker beside the chat field (render thread, ImGui): a button
// that opens a grid of every emote the game has, in category order; a click inserts `:name: ` at the
// cursor.

#pragma once

#include "ui/chat_insert.h"

#include <optional>

namespace ui::chat_emoji_picker {

// Close the grid (the bar opened or closed).
void Close();

// Draw the button of side `size` at the cursor, and toggle the grid when it is clicked. True on the
// click, so the caller can hand the keyboard back to the field.
bool DrawButton(float size);

// Draw the grid, its top right corner at (anchorRightX, topY), when it is open. A click on an emote
// closes it and returns the edit that inserts it at byte `cursorByte` of the field.
std::optional<ui::chat_input::Insert> DrawGrid(float anchorRightX, float topY, size_t cursorByte);

}  // namespace ui::chat_emoji_picker

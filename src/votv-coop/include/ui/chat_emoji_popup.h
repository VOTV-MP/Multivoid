// ui/chat_emoji_popup.h -- the emoji suggestion list under the chat field (render thread, ImGui).
//
// While the text before the cursor ends in `:` and at least one emote-name character, at the start of
// the line or after a space, the popup lists the emotes whose names match; Tab inserts the highlighted
// one, Up/Down choose and a click picks. The command popup owns lines that begin with `/`.

#pragma once

#include "ui/chat_insert.h"

#include <optional>

namespace ui::chat_emoji_popup {

// Drop the list (the bar opened, closed or turned into a command line).
void Reset();

// Re-derive the list for the text up to the cursor. Cheap when neither the text nor the cursor nor
// the set of emotes changed since the last call.
void Refresh(const char* buf, int cursorPos);

// Whether the list has entries to show and to choose from.
bool Visible();

// Move the highlight by one (-1 up, +1 down), wrapping.
void Move(int dir);

// The edit that inserts the highlighted emote and the space after it, when the list has one.
std::optional<ui::chat_input::Insert> Accept();

// Draw the list at (x, y), at most `colW` wide; the edit a click on an entry asks for, if any.
std::optional<ui::chat_input::Insert> Draw(float x, float y, float colW);

}  // namespace ui::chat_emoji_popup

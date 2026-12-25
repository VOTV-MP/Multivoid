// ui/chat/chat_editor_detail.h -- what the channel editor's window (chat_editor.cpp) asks of the two files under it: the
// table of rows (chat_editor_rows.cpp) and the sentences and preview (chat_editor_preview.cpp). Neither calls back into
// the window but through what it is handed. A private header of ui/chat (src tree). Game thread.

#pragma once

#include "ui/chat/chat_editor_parts.h"
#include "ui/native_window_frame.h"

#include <string>

namespace ui::chat_editor::detail {

// ---- the table of rows (chat_editor_rows.cpp) ----

// What the rows work on and whom they tell.
struct RowHost {
    coop::chat_channels::Table* draft = nullptr;              // the channels being edited
    void (*clicked)(void* widget, void* params) = nullptr;    // every button of the rows
    void (*changed)() = nullptr;                              // after a field changed the draft
};

// A typed name as it is kept: the name filter's characters, no space at either end.
std::string CleanName(const std::string& name);
// The column heads, a row for each of the most channels there can be, and [Add a channel]. False when a widget did not
// spawn.
bool BuildRows(void* column, const ui::native_window_frame::Frame& frame, const RowHost& host);
// Every cell from the draft: after the window shows, and after a row is added, moved, removed or clicked.
void PaintRows();
// What the button of a row, or [Add a channel], does to the draft. False for any other widget.
bool ClickRows(void* widget);
// The field that holds the keyboard is left, its name cleaned. False when none held it.
bool LeaveFields();
void ForgetRows();
void DevRows(DevParts& out);

// ---- the words and the preview (chat_editor_preview.cpp) ----

bool BuildWords(void* column);
// The sentences of `table`, or what `refusal` says in their place, and the preview of the chat `table` gives.
void PaintWords(const coop::chat_channels::Table& table, const coop::chat_channels::Refusal& refusal);
void ForgetWords();
void DevWords(DevParts& out);

}  // namespace ui::chat_editor::detail

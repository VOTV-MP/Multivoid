// ui/chat/chat_editor_parts.h -- [dev] what a drill reads of the open channel editor (ui/chat/chat_editor): the channel
// rows' widgets and texts, the buttons and the sentences, filled by the editor's files. Game thread.

#pragma once

#include "coop/comms/chat_channels.h"

#include <array>
#include <string>

namespace ui::chat_editor {

struct DevRow {
    void*       nameEdit = nullptr;      // the name field's edit box, to press
    std::string name;                    // what the field holds, UTF-8
    bool        nameFocused = false;
    void*       sign = nullptr;          // the sign's value button; null on the main row
};

struct DevParts {
    int   rows = 0;                      // the channels
    std::array<DevRow, coop::chat_channels::kMaxRows> row{};
    void* add = nullptr;
    void* done = nullptr;
    std::array<void*, coop::chat_channels::kMaxRows> words{};   // the text blocks of the shown sentences or refusal
    int   lines = 0;
    bool  takesClicks = false;           // a click whose press begins now would answer
};

}  // namespace ui::chat_editor

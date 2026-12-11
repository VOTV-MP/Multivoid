// ui/chat_insert.h -- one edit the chat bar's emoji pickers ask of its text field.
//
// The field's buffer belongs to ImGui while the field is active, so a pick is not applied where it is
// made: chat_input queues it and applies it inside the next frame's InputText callback.

#pragma once

#include <cstddef>
#include <string>

namespace ui::chat_input {

// Replace `len` bytes of the field at `from` with `text`.
struct Insert {
    size_t      from = 0;
    size_t      len = 0;
    std::string text;
};

}  // namespace ui::chat_input

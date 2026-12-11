// ue_wrap/chat/emoji_sheet.h -- extracts the game's built-in email/chat emojis into a BGRA
// atlas using reflected UKismetRenderingLibrary + DataTable reads.
//
// Engine-wrapper layer (principle 7): no coop, network, or UI state.

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ue_wrap::chat_emoji {

struct Entry {
    std::string name;      // shortcode without colons, e.g. "alien"
    float u0 = 0.f, v0 = 0.f;
    float u1 = 1.f, v1 = 1.f;
};

struct Atlas {
    unsigned width = 0;
    unsigned height = 0;
    std::vector<uint8_t> bgra;
    std::vector<Entry> entries;
};

// Trigger an asynchronous game-thread extraction if not loaded yet. Safe from any thread.
void RequestLoad();

// Thread-safe access to the extracted atlas (nullptr until ready).
std::shared_ptr<const Atlas> Snapshot();

}  // namespace ue_wrap::chat_emoji

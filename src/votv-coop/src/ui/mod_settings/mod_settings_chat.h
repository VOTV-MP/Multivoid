// ui/mod_settings/mod_settings_chat.h -- the chat's two rows of Multiplayer: Co-op rules: Chat, whose value is the choice the
// hosted server's chat.json keeps (coop/server_profile/chat_choice) and not a config row, and Chat channels with its button. The
// host's own table is held here beside the staged word until the game's Apply writes it. A private header of
// ui/mod_settings (src tree). Game thread.

#pragma once

#include "mod_settings_detail.h"

#include "coop/comms/chat_channels.h"

#include <string>
#include <vector>

namespace ui::mod_settings::detail::chat_setting {

// The Chat row's value as its word in the file, the same written, and its choices, each with the sentences of its channels.
// A write the file did not take is Refused.
std::string Read();
coop::config::SetResult Write(const std::string& token);
void Options(std::vector<Option>& out);

// The [Set up...] button: the channel editor (ui/chat/chat_editor) over the channels the page's choice shows.
void SetUp();
// What the page gives the editor: the choice it shows now as its word, applied or not, and where the finished table goes.
// The page's side hands them over at each opening of the screen (mod_settings_stage), since this file calls none of it.
struct Page {
    std::string (*chosen)() = nullptr;
    void (*done)(const coop::chat_channels::Table&) = nullptr;
};
void Attach(const Page& page);

// The host's own table, held until Apply or a drop.
void Hold(const coop::chat_channels::Table& table);

// Whether the row of `e` holds a change whatever preset is picked: a held own table that differs from the stored one.
bool Edited(const Entry& e);

// Whether a refused write of the row of `e` leaves it staged, its held table with it, so the next Apply tries again.
bool KeepsRefused(const Entry& e);

// The held table is forgotten and the editor closed, wherever the stage is dropped.
void DropPending();

}  // namespace ui::mod_settings::detail::chat_setting

// coop/server_profile/chat_choice.h -- the host's choice of chat for the server this install hosts: the preset and the own table
// that server's chat.json keeps (coop/comms/chat_channels_file). A running host session's choice is the file of the folder
// that session opened; outside one it is the folder hosting would open. A SERVER RULE: only the host writes it.

#pragma once

#include "coop/comms/chat_channels.h"
#include "coop/comms/chat_channels_file.h"

#include <string>

namespace coop::chat_choice {

// Once per host session start, in place of chat_channels_file::LoadAtHostStart, whose answer it returns; the session's
// folder is kept until the table is reset.
coop::chat_channels::Table LoadAtHostStart(const std::wstring& serverDir);

// The choice as the file holds it: one channel for everyone with no folder, no file or a refused one. Creates nothing.
// Game thread, cold.
coop::chat_channels_file::Stored Read();

// Write the choice. In a running host session the table it asks for becomes the live one and goes to every guest, also
// when the write failed. False when nothing was written: a failed write, which the host is told, or a table the check
// refuses, which is not taken. Game thread, cold.
bool Write(const coop::chat_channels_file::Stored& stored);

// The folder Read reads and Write writes now, empty for none. Creates nothing. Game thread, cold.
std::wstring Folder();

}  // namespace coop::chat_choice

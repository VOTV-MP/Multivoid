// coop/comms/chat_words.h -- the words of the chat's channels in this player's language: a channel's name, who hears it,
// and the lines a player is told about them. A channel's own name is the host's text and stays as written.

#pragma once

#include "coop/comms/chat_channels.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace coop::net {
enum class ChatAnswerReason : uint8_t;
}  // namespace coop::net

namespace coop::chat_words {

// The channel's name: a preset's word translated, or the host's own name. Any thread.
std::string Name(const coop::chat_channels::Channel& row);

// Who hears a line written to the channel, as the label says it: by the hearers, never by the name alone. The second
// form puts `name` where the channel's own stands, for a label that has to cut it. Any thread.
std::string Hearers(const coop::chat_channels::Channel& row);
std::string Hearers(const coop::chat_channels::Channel& row, const std::string& name);

// `name` when `fits` takes it, else its longest start of whole characters with "..." behind it that `fits` takes, else
// "..." alone. Pure.
std::string CutName(const std::string& name, const std::function<bool(const std::string&)>& fits);

// Whether the bar says who hears at all: not when the table is one channel that everyone hears. Pure.
bool NeedsLabel(const coop::chat_channels::Table& table);

// What row `row` of the table does, as a sentence for the host: by who hears it, then how a line reaches it, the first row
// being the main channel. Empty past the last row. Any thread.
std::string Sentence(const coop::chat_channels::Table& table, size_t row);
// One sentence per row, in the rows' order. Any thread.
std::vector<std::string> Sentences(const coop::chat_channels::Table& table);

// A preset's name, as the host picks it. Any thread.
const char* PresetName(coop::chat_channels::Preset preset);

// What the host can do about a table the check refuses, naming the channel by its row's number; empty for a table the
// check takes. Any thread.
std::string RefusalText(const coop::chat_channels::Refusal& refusal);

// The one line a player is told about a line of their own. NobodyNear adds how to reach everyone when the live table has
// a channel that everyone hears behind a sign and the open tab is the main one, where signs are read. Game thread.
std::string AnswerText(coop::net::ChatAnswerReason reason, uint16_t metres);

// Said to everyone when the host's table changes, and by the bar at the Enter it holds back. Any thread.
const char* HostChangedText();
const char* LookAgainText();

// CutName's rules, the sentences' choice of words and the refusals' rows, on made-up names and tables. Run at each session start; prints `chat-words selftest: ALL PASS (N checks)` or one
// `FAIL` line per failing case.
bool RunSelftest();

}  // namespace coop::chat_words

// coop/comms/chat_channels_file.h -- the channel table's file, chat.json in the hosted server's folder, beside
// bans.json: the preset the host chose, and the host's own table kept apart, so another preset never loses it. No ids
// are kept: they are the session's. A file that cannot be read whole, has a version this build does not know or holds
// a row the check refuses is left as it is, and everyone hears everyone; a writer keeps a copy of it first (KeepRefused).

#pragma once

#include "coop/comms/chat_channels.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace coop::chat_channels_file {

// A file over this is refused without being read.
inline constexpr std::uintmax_t kMaxBytes = 64 * 1024;

struct Stored {
    coop::chat_channels::Preset preset = coop::chat_channels::Preset::OneForEveryone;
    std::optional<coop::chat_channels::Table> own;  // none until the host has made one; preset Own needs it
};

// The word the file writes for a preset, which the page's choices use too, and back; false for a word this build does not
// know. Pure.
const char* WordOfPreset(coop::chat_channels::Preset preset);
bool PresetOfWord(std::string_view word, coop::chat_channels::Preset* out);

// The rows a stored choice asks for, without ids: the host's own table, or the preset's. Own with none stored starts from
// the default rows. Pure.
coop::chat_channels::Table RowsFor(const Stored& stored);

enum class Outcome : uint8_t { Missing, Loaded, Refused };

struct ReadResult {
    Outcome     outcome = Outcome::Missing;
    Stored      stored;      // One for everyone unless outcome is Loaded
    int         row = 0;     // the row of `own` a refusal names, from 1; 0 when the fault is the whole file's
    std::string why;         // the refusal in English, for a log line; it quotes nothing of the file
};

// Read `<serverDir>\chat.json`. Writes nothing. An empty serverDir is read as Missing. Any thread.
ReadResult Read(const std::wstring& serverDir);

// Write the file whole, by rename. The caller has passed the own table through Check. False when nothing was written:
// an empty serverDir, or a failed write (logged). Any thread.
bool Write(const std::wstring& serverDir, const Stored& stored);

// For a writer, before it writes over the file: one that Read refuses is copied to chat.json.refused beside it, the
// newest only, with one log line. A copy that fails is logged and nothing else. Any thread.
void KeepRefused(const std::wstring& serverDir);

// Host, once at the session's start: read the file and, when it is refused, log it and tell the host once. Returns the
// rows the file asks for, without ids; one channel for everyone when there is no file or it is refused.
coop::chat_channels::Table LoadAtHostStart(const std::wstring& serverDir);

// The file's round trip and its refusals in a scratch folder of its own, never a server's. Once per process; prints
// `chat-file selftest: ALL PASS (N checks)` or one `FAIL` line per failing case.
bool RunSelftest();

}  // namespace coop::chat_channels_file

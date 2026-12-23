// coop/content_policy/server_memory.h -- the servers a client remembers an answer for: which custom content it said yes
// or no to, under the host's PROVED key (peer_admission), in ModDataDir()/content_servers.txt.
//
// The file is the client's own and is never trusted: a line is
//     gen:<64 lowercase hex>|<kind>=<yes|no>[,<kind>=<yes|no>]...|<nick>|<yyyy-mm-dd>
// and a line that breaks any rule (the key's shape, a kind this build does not know, a repeated kind, a nick with a
// control character or past 32 characters, a date that is not one, 512 bytes, the 257th line) is skipped and noted
// once. A kind a line does not name is UNASKED for that server, so a new kind is asked on its own and merged into the
// line. SSH's known_hosts shape; MTA's browser keeps the same two tiers, a request answered for the session and a
// standing list that outlives it (reference/mtasa-blue/Client/cefweb/CWebCore.cpp:572-600, ResetFilter).
//
// THREAD: the game thread only (the load at boot, the clicks of the pop-up and the settings). The gates the net and the
// render threads ask are the policy's atomics, never this table. No lock.

#pragma once

#include "coop/content_policy/content_kind.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace coop::content_policy::server_memory {

enum class Answer : uint8_t { Unasked, Yes, No };

inline constexpr size_t kMaxLines = 256;       // the oldest date is dropped past it
inline constexpr size_t kMaxLineBytes = 512;
inline constexpr size_t kMaxNickChars = 32;

// A host key as the file names it: "gen:" and 64 lowercase hex digits. False for an empty key, which is no memory.
bool IsHostKey(const std::string& key);

// Reads the file once (boot, game thread) and runs the pure selftest first, once per process. No data folder, no file
// or a file that cannot be read is an empty table, never an error that stops the boot.
void Load();

// This server's remembered answer for a kind; Unasked when the server or the kind is not in the table.
Answer Remembered(const std::string& hostKey, Kind kind);

// Remembers the answers that are not Unasked under `hostKey`, merging them into the line the server already has, and
// rewrites the file whole. `nick` is the host's displayed nick: it is filtered and capped here, so a `|`, a control
// character or a long nick never reaches the file as it came. False when the key is not a host key (nothing is
// written) or the file could not be written (the table in memory holds the answer for this run).
bool Remember(const std::string& hostKey, const std::string& nick, const Answer (&answers)[kKindCount]);

// Takes back this server's remembered yes of each kind `answered` holds an answer for, for an answer given without
// Remember; a remembered no stays, and a server left with no answer loses its line. False when the file could not be
// written.
bool ForgetYes(const std::string& hostKey, const Answer (&answered)[kKindCount]);

// Drops every remembered server and rewrites the file empty. False when the file could not be written.
bool ForgetAll();

size_t Count();

// Dev, for a drill that adds and forgets servers and must leave the player's own: the whole table as the file writes it, and
// such a text made the table and the file again. False when a line of it was refused or the file could not be written.
std::string DevText();
bool DevPutText(const std::string& text);

// The un-gated boot selftest of the pure parts (grammar, caps, merge, nick filter), over crafted lines. Once per
// process; later calls return the first verdict silently.
bool RunSelftest();

}  // namespace coop::content_policy::server_memory

// coop/commands/command_sync.h -- the in-game transport of the commands folder: the chat input's
// `/` route, the two wire kinds (CommandRequest, CommandReply), the player record a command sees,
// the per-sender rate limit and the permission system's check.
//
// The folder's model files (command_line, command_targets, command_registry, command_dispatcher)
// stay engine-free; this one reaches the session, the roster ledger, the players registry and the
// game thread. The host dispatches every command: its own line locally, a client's line as a
// request answered privately, line by line, to that client alone. A reply that can only be made
// later goes through ReplyTo with the asker's address (slot and occupancy generation) and is
// dropped when the slot changed hands.

#pragma once

#include "coop/commands/command_complete.h"
#include "coop/commands/command_registry.h"
#include "coop/commands/command_targets.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace coop::net {
class Session;
struct CommandReplyPayload;
}  // namespace coop::net

namespace coop::moderation::cremate {
struct ReplySeat;
}  // namespace coop::moderation::cremate

namespace coop::permissions::moderators {
enum class TripStands : uint8_t;
}  // namespace coop::permissions::moderators

namespace coop::command_sync {

// Store the session pointer (subsystems Install, beside chat_sync's). Atomic.
void Install(coop::net::Session* s);

// Whether a trip to the crematorium still stands (coop/permissions/moderators, JudgeTrip): the host's always; a
// client's while its seat holds the same occupancy, the id proved for it holds multivoid.cremate, asked as the
// dispatcher asks a command's node, and `targetId` is no moderator now. The /cremate order carries it. Game thread.
coop::permissions::moderators::TripStands CremateStillMay(const coop::moderation::cremate::ReplySeat& caller,
                                                          std::string_view targetId);

// THE production registry: filled once, on first use, with the built-ins; it exists for the
// process with or without a session (solo play dispatches too). The verbs of later lanes register
// into it. Game thread.
coop::commands::Registry& Commands();

// A snapshot of the command tree for autocomplete, safe from any thread. Null until the game
// thread builds it; calling this queues the build if none exists yet.
std::shared_ptr<const coop::commands::CompletionCatalog> CompletionSnapshot();

// The text after a chat line's `/`. Any thread; it posts to the game thread, where a line longer
// than a CommandRequest carries is refused on every peer with "That line is too long.", a process
// with no running session or a host runs the line itself and a client in a running session sends it
// to the host as a CommandRequest. A client never dispatches: its bare `/` shows the help hint
// itself, with nothing sent.
//
// `answer`, when given, is a page of ours that says the outcome in its own words: each reply this process makes while the
// line runs goes to it and to the log, and neither to the feed nor to the reply observers. A client's line is answered
// later by the host, so there the reply takes its usual way and `answer` is not called.
using AnswerSink = void (*)(std::string_view line);
void Submit(std::string line, AnswerSink answer = nullptr);

// A line a page of ours sends for a joined player, meant for the host alone: when it runs, a process that is not a client in
// a session drops it with a warning and never runs it here.
void SubmitToHost(std::string line);

// HOST: a client's CommandRequest, called by the world dispatcher for the transport slot `slot`.
// Takes the slot's rate first and only then judges the bytes, so a flood of malformed lines is
// limited like any other; returns at once on a process that does not host. Game thread.
void OnRequest(const uint8_t* bytes, size_t len, int slot);

// The one way a reply reaches a caller, now or later: a remote slot (this process hosting) gets a
// CommandReply only while the slot still holds the one who asked (`to.generation`); the console
// and the local operator get the line in their own feed. Game thread.
void ReplyTo(const coop::commands::Caller& to, std::string_view line);

// CLIENT: the host's answer line, shown as a private feed line. Game thread.
void OnReply(const coop::net::CommandReplyPayload& p);

// The words this machine shows for a reply line, which travels in English: its own language for the replies the mod
// translates where they are read (the cheats being off, a right not given, rights that could not be marked or read),
// else `asItCame`.
// Any thread.
std::wstring Worded(std::string_view line, const std::wstring& asItCame);

// The observers of every delivered reply line: the Players page, which shows the answer to its own press, and the dev
// drills. A fixed list of kMaxReplyObservers, game thread. Add is idempotent by function and returns false for a full list
// (an [ERROR] says so); Remove of a function not held is a no-op.
inline constexpr unsigned kMaxReplyObservers = 4;
bool AddReplyObserver(void (*fn)(std::string_view line));
void RemoveReplyObserver(void (*fn)(std::string_view line));

// A slot's occupant left: its rate bucket and notice clocks start over. Game thread.
void OnSlotDisconnected(int slot);

// The session ended: every bucket and clock starts over. Game thread.
void OnDisconnect();

}  // namespace coop::command_sync

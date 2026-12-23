// coop/commands/moderation_command_parts.h -- what the two files of moderation commands share
// (moderation_commands, mute_commands): the resolved target, the lines that tell the other admins, the action
// record and the line for a result a command does not map. Private to the folder.

#pragma once

#include "coop/commands/command_dispatcher.h"
#include "coop/moderation/moderation.h"
#include "coop/permissions/action_log.h"

#include <string>
#include <string_view>
#include <vector>

namespace coop::commands::moderation {

// One reply line to a caller, and one admin action recorded: the ports of both command files.
using NotifyFn = void (*)(const Caller& to, std::string_view line);
using RecordFn = void (*)(const coop::permissions::Action& action);

// The reply to a guest who would change a mute or a ban the host made.
inline constexpr const char* kHostsRecord = "The host did this: only the host can change it.";

// The maker a mute or a ban keeps: "" for the console (the host), else the caller's proved id. False, with the
// refusal replied, for a guest whose identity is not proved: it must never write a record that reads as the host's.
bool MakerOf(Context& ctx, std::string* by);

// The first eight characters of a player id.
std::string ShortId(const std::string& id);

// Whether `s` is 8 to 32 lower-case hex digits: what names a player by the start of an id.
bool IsHexPrefix(const std::string& s);

// "Could not <verb> <who> (<result>).", for a result a command does not map to a line of its own.
std::string Unmapped(const char* verb, const std::string& who, coop::moderation::ModResult r);

const PlayerView* ViewOf(const std::vector<PlayerView>& players, int slot);

coop::moderation::PlayerToken TokenOf(const PlayerView& v);

// The player the argument at `arg` resolved to (the dispatcher resolved it against the same list), or null.
const PlayerView* TargetView(const Context& ctx, size_t arg);

// The typed reason, empty when none was given.
std::string ReasonText(const Context& ctx, size_t arg);

std::string IdOrUnproved(const std::string& id);

// The record of an admin action on a player, the description being the command line.
coop::permissions::Action ActionOf(const Context& ctx, const std::string& targetId, const std::string& targetName,
                                   const std::string& description);

// Writes ActionOf through `log`; a null `log` records nothing.
void Record(RecordFn log, const Context& ctx, const std::string& targetId, const std::string& targetName,
            const std::string& description);

// Who is told of an action: every player the dispatcher listed as holding the notify node, and the host's own
// feed when a client acted (the host's reply is its own).
std::vector<Caller> NotifyRecipients(const Context& ctx);

// "<caller> <verb> <target>[: <reason>]" to each of NotifyRecipients.
void NotifyOthers(NotifyFn notify, const Context& ctx, const char* verb, const std::string& target,
                  const std::string& reason);

}  // namespace coop::commands::moderation

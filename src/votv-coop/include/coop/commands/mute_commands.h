// coop/commands/mute_commands.h -- the mute as commands: /mute and /unmute.
//
// The same shape as coop/commands/moderation_commands: this file registers the roots into a Registry and the
// handlers reach the mute through the PORTS handed in, captured by value. The production registry is given
// the real ports (coop/moderation/mute, mute_list, command_sync); the selftest gives its own Registry fakes.
// The dispatcher has already decided who may run a command and has checked its qualifiers: a handler never
// asks the permission system. It does judge the one rule the dispatcher has no node for, that nobody mutes
// or unmutes themselves, by comparing player ids.
//
// Engine-free like the model files. Register the two roots after the dispatcher's builtins; /unmute shares
// /mute's node, so they register together.

#pragma once

#include "coop/commands/command_registry.h"
#include "coop/commands/command_targets.h"
#include "coop/moderation/moderation.h"
#include "coop/moderation/mute_list.h"
#include "coop/permissions/action_log.h"

#include <string>
#include <string_view>
#include <vector>

namespace coop::commands::mute {

namespace mod = coop::moderation;

struct Ports {
    // `by` is the maker the record keeps: "" for the host, else the guest's proved id.
    mod::ModResult (*mute)(const mod::PlayerToken& token, long long untilUnix, const char* reason,
                           const char* by) = nullptr;
    mod::ModResult (*muteOffline)(const char* id, const char* nick, long long untilUnix, const char* reason,
                                  const char* by) = nullptr;
    mod::ModResult (*unmute)(const char* playerId, const char* by) = nullptr;
    // Every mute record, the newest first (coop::mute_list::List): an ended one may still be in it.
    std::vector<coop::mute_list::Entry> (*muted)() = nullptr;
    // Whether a mute or a lift will be there after a restart; asked after the verb (coop::mute_list::Persisted).
    bool (*persisted)() = nullptr;
    // The clock a command's duration is read against, unix seconds.
    long long (*now)() = nullptr;
    // A running hosted session: the verbs act only inside one.
    bool (*hosted)() = nullptr;
    // The nick a seen-players record holds for an id, for an offline target; empty when there is none.
    std::string (*recordNick)(std::string_view id) = nullptr;
    // One reply line to a caller, now or later.
    void (*notify)(const Caller& to, std::string_view line) = nullptr;
    // Records an admin action the verb carried out; null records nothing.
    void (*log)(const coop::permissions::Action& action) = nullptr;
};

// Registers /mute and /unmute into `reg`, in that order. False (and the registry as it was after the last root
// that registered) when a root is refused.
bool Register(Registry& reg, const Ports& p);

}  // namespace coop::commands::mute

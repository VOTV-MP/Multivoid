// coop/commands/command_dispatcher.h -- one line to one verb.
//
// Engine-free (no ue_wrap include). The dispatcher is the ONE place a command's permission is
// asked: it splits the line, walks to the verb (an alias through its expansion), asks the
// caller's Policy, parses and resolves the arguments, calls the handler and collects its reply
// lines. A handler checks nothing itself (the one exception is /help, which lists what the caller
// may use). A command's qualifiers -- who may act on an offline player (and on an id the host has
// no record of, only the console), who cannot be acted on, who is told -- are checked here, before
// the handler; a handler receives their answers and never asks the permission system. MTA's shape: one command table, checked once at dispatch, the command's default
// passed into the check (reference/mtasa-blue/Server/mods/deathmatch/logic/CConsole.cpp:68-69).

#pragma once

#include "coop/commands/command_registry.h"
#include "coop/commands/command_targets.h"
#include "coop/permissions/context_set.h"
#include "l10n/mark.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace coop::commands {

// `check` answers whether `caller` may use `node`; `defaultGranted` is the node's declared
// default, for a holder with nothing set. `pick` is the one source of chance (`@r`).
using CheckFn = bool (*)(const Caller& caller, std::string_view node, bool defaultGranted);

struct Policy {
    CheckFn check = nullptr;  // null refuses everything: a policy that was never installed
    int (*pick)(int count) = nullptr;
    // A third party's answer, for a Notify qualifier. Null: nobody is notified.
    bool (*holds)(std::string_view playerId, std::string_view node, bool defaultGranted) = nullptr;
    // Whether `node` is set on the player or a group it inherits, a wildcard not counting, for an
    // Exempt qualifier. Null: an Exempt target is refused as "identity is not proved yet".
    bool (*isExplicit)(std::string_view playerId, std::string_view node) = nullptr;
    // Whether the host has any record of the player id, for a GateOffline qualifier: an offline
    // target the host never saw is refused to a caller that is not the console. Null: every id is
    // unseen.
    bool (*known)(std::string_view playerId) = nullptr;
    // The clock a Duration argument is measured from: unix seconds. Null: a line that reaches a
    // Duration argument is refused ("The clock is not available.").
    long long (*nowSeconds)() = nullptr;
    // Whether the player id is a moderator (coop/permissions/moderators), whom nobody but the host acts on: asked
    // for a spec with an Exempt qualifier. Null: such a target is refused as "identity is not proved yet".
    bool (*guarded)(std::string_view playerId) = nullptr;
};

// What a handler sees, for the handler call only. The caller, the spec, the players, the registry
// and the policy outlive no further than the call; a handler that defers work copies what it
// needs (slots, player ids, texts, the caller's slot and generation). `args` is the spec's
// EFFECTIVE argument list (Registry::ArgsOf: its targeted ancestors' arguments, then its own);
// each vector has one entry per `args` index. `given[i]` is false for an absent optional
// argument; `targets[i]` is filled for Player / PlayerOrId / Players (an offline PlayerOrId target
// has `offline` set, `offlineId`, and no slots), `integers[i]` for Integer and Duration (an
// absolute expiry in epoch seconds; 0 for the word `forever` where the argument takes it),
// `booleans[i]` for Boolean, `contexts` for the Contexts argument; `texts[i]` is the word (the raw
// remainder for Rest and Contexts) for every kind.
// `notifySlots` is filled for a spec with a Notify qualifier: the seated slots, other than the
// caller's and the host's, that hold its node (`<the spec's node>.<name>`, or the qualifier's own
// `node` when it names one).
struct Context {
    const Caller& caller;
    const CommandSpec& spec;
    const std::vector<PlayerView>& players;
    const Registry& registry;
    const Policy& policy;
    std::vector<const ArgSpec*> args;
    std::vector<TargetResult> targets;
    std::vector<long long> integers;
    std::vector<std::string> texts;
    std::vector<bool> given;
    std::vector<bool> booleans;
    coop::permissions::ContextSet contexts;
    std::vector<std::string> replies;
    std::vector<int> notifySlots;

    void Reply(std::string line) { replies.push_back(std::move(line)); }
};

// Whether the caller holds `node`, asked as Dispatch asks it: for a handler whose answer depends on what its line names.
bool Holds(const Context& ctx, std::string_view node);

// The reply of a command that acts only inside a running hosted session, run outside one: the one
// definition, used by every domain's handlers.
inline constexpr const char* kNoSession = "There is no hosted session.";

// The reply of a command that net.cheats holds back. Marked for translation: each peer shows it in its own language.
inline constexpr std::string_view kCheatsOff = L10N_MARK("Cheats are off in this game.");

// A guest's /tphere the host refused over the guest's own place (coop/player/firm_ground): the guest sits in a vehicle,
// or stands on no firm ground. Marked for translation as above.
inline constexpr std::string_view kGetOutFirst = L10N_MARK("Get out first: nobody was brought into a vehicle.");
inline constexpr std::string_view kNoFirmGround = L10N_MARK("You are not on open, firm ground: nobody was brought.");

// The refusal of a command whose node the caller does not hold. Its %s is the guest's words for a right of the rights
// table (coop/permissions/rights_lines.h), else the command's path. Marked for translation: each peer shows it in its
// own language.
inline constexpr std::string_view kNotGiven = L10N_MARK("The host has not given you this: %s.");

// The refusal of `subject`, as it travels, and its reading: whether `line` is such a refusal, with what stands in its
// %s as `subject` (a view into `line`).
std::string NotGiven(std::string_view subject);
bool NotGivenSubject(std::string_view line, std::string_view& subject);

// The node every permission change's Notify qualifier names: its holders are told of each change.
// RegisterBuiltins declares it; this is its one spelling.
inline constexpr const char* kAdminLogNode = "multivoid.admin.log";

// A refusal or a usage error sets no `ran`; its one reply line says why.
struct DispatchResult {
    bool ran = false;
    std::vector<std::string> replies;
};

// What an empty line (a bare `/`) is answered with: by Dispatch, and by a client, which never
// dispatches and shows it itself. The literal is marked for translation and NUL-terminated, so a
// client looks it up with l10n::T(kHelpHint.data()).
inline constexpr std::string_view kHelpHint = L10N_MARK("Type /help for the commands.");

// `line` is the text after the `/`. Game thread on the host (its callers); pure here.
DispatchResult Dispatch(const Registry& reg, const Caller& caller, std::string_view line,
                        const std::vector<PlayerView>& players, const Policy& policy);

// Declares `multivoid.command.selector` and registers `/help`, the first command.
bool RegisterBuiltins(Registry& reg);

}  // namespace coop::commands

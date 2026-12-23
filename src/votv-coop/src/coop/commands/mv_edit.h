// coop/commands/mv_edit.h -- the edit of one holder, which the changing leaves of `/mv` share: who the leaf acts
// on, the one edit the host is asked for, and the notice a change sends, defined in mv_commands.cpp; and the
// `rights` leaf of mv_rights.cpp, which the tree hangs under `user`. Private to the folder.

#pragma once

#include "coop/commands/mv_commands.h"
#include "coop/permissions/model.h"

#include <functional>
#include <string>
#include <string_view>

namespace coop::commands::mv {

using ChangeFn = std::function<bool(coop::permissions::Model&, std::string*)>;

// The edit one changing leaf asks the host for: the holder, the closure over the copy, the canonical
// line (after `/mv `) and what the action says it acted on.
struct Edit {
    coop::permissions::HolderKey key{coop::permissions::HolderKind::User, std::string()};
    ChangeFn change;
    std::string canonical;
    std::string targetType, targetId, targetName;
};

// `s` with its ASCII capitals lowered.
std::string Lowered(std::string s);

// The first eight characters of a player id, as a reply names it.
std::string ShortId(const std::string& id);

// "<nick>: <canonical>" to every notify slot the dispatcher listed and, when a client acted, to the
// host's own feed when it holds the log node (the host's reply is its own).
void NotifyChange(const Ports& p, const Context& ctx, const std::string& line);

// Hands the host the edit, sends every line it composed, tells the others of a change, and says what the host did.
coop::permissions::host::ApplyOutcome RunEdit(const Ports& p, Context& ctx, Edit edit);

// The holder a `user <who>` or `group <name>` leaf acts on. False with `*refusal` for a group word
// that is no group name. `key.name` is the proved id (or the offline id), or the word lower-cased.
bool HolderOf(const Ports& p, const Context& ctx, bool isUser, Edit* edit, std::string* refusal);

// `rights`, the leaf of `user <who>`.
CommandSpec RightsSpec(const Ports& p);

}  // namespace coop::commands::mv

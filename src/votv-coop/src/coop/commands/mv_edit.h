// coop/commands/mv_edit.h -- the edit of one holder, which the changing leaves of `/mv` share: who the leaf acts
// on, the one edit the host is asked for, and the notice a change sends. Defined in mv_commands.cpp. Private to
// the folder.

#pragma once

#include "coop/commands/mv_commands.h"
#include "coop/permissions/model.h"

#include <functional>
#include <string>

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

// "<nick>: <canonical>" to every notify slot the dispatcher listed and, when a client acted, to the
// host's own feed when it holds the log node (the host's reply is its own).
void NotifyChange(const Ports& p, const Context& ctx, const std::string& line);

// Hands the host the edit, sends every line it composed, and tells the others of a change.
void RunEdit(const Ports& p, Context& ctx, Edit edit);

// The holder a `user <who>` or `group <name>` leaf acts on. False with `*refusal` for a group word
// that is no group name. `key.name` is the proved id (or the offline id), or the word lower-cased.
bool HolderOf(const Ports& p, const Context& ctx, bool isUser, Edit* edit, std::string* refusal);

}  // namespace coop::commands::mv

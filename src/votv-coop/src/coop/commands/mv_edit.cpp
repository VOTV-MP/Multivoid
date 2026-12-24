// coop/commands/mv_edit.cpp -- see mv_edit.h. The notice is LuckPerms' (actionlog/LogDispatcher.java:70-81, MIT,
// THIRD-PARTY-NOTICES.md): every online holder of the log node but the actor receives it.

#include "mv_edit.h"

#include "coop/commands/action_source.h"
#include "coop/commands/command_dispatcher.h"
#include "coop/permissions/action_log.h"
#include "coop/permissions/node.h"
#include "coop/permissions/permission_edit.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace coop::commands::mv {

std::string Lowered(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
    }
    return s;
}

std::string ShortId(const std::string& id) { return id.substr(0, 8); }

namespace {

namespace perm = coop::permissions;

// A player as a person reads it: the seated nick, else the seen-players record's, else the first
// eight characters of the id.
std::string UserDisplay(const Ports& p, const Context& ctx, const std::string& id) {
    for (const PlayerView& v : ctx.players)
        if (v.playerId == id && !v.nick.empty()) return v.nick;
    const std::string recorded = p.recordNick != nullptr ? p.recordNick(id) : std::string();
    return recorded.empty() ? ShortId(id) : recorded;
}

}  // namespace

void NotifyChange(const Ports& p, const Context& ctx, const std::string& line) {
    for (const PlayerView& v : ctx.players) {
        if (std::find(ctx.notifySlots.begin(), ctx.notifySlots.end(), v.slot) == ctx.notifySlots.end())
            continue;
        Caller to;
        to.slot = v.slot;
        to.generation = v.generation;
        p.notify(to, line);
    }
    if (ctx.caller.slot > 0 && p.hostHoldsLog()) {
        Caller host;
        host.slot = 0;
        host.isOperator = true;
        p.notify(host, line);
    }
}

perm::host::ApplyOutcome RunEdit(const Ports& p, Context& ctx, Edit edit) {
    perm::Action action;
    FillSource(ctx, action);
    action.targetType = edit.targetType;
    action.targetId = edit.targetId;
    action.targetName = edit.targetName;
    action.description = "/mv " + edit.canonical;

    // Every declared node, for the owner invariant: no delegate may take one from the host.
    std::vector<std::string> nodes;
    ctx.registry.ForEachNode([&](const NodeDecl& d) { nodes.push_back(d.node); });

    const perm::host::ApplyResult result = p.apply(edit.key, edit.change, ctx.caller.isOperator, nodes, action);
    if (result.outcome == perm::host::ApplyOutcome::NoSession) {
        ctx.Reply(kNoSession);
        return result.outcome;
    }
    for (const std::string& line : result.replies) ctx.Reply(line);
    if (result.outcome == perm::host::ApplyOutcome::Changed)
        NotifyChange(p, ctx, "[mv] " + action.sourceName + ": " + edit.canonical);
    return result.outcome;
}

bool HolderOf(const Ports& p, const Context& ctx, bool isUser, Edit* edit, std::string* refusal) {
    if (isUser) {
        const TargetResult& t = ctx.targets[0];
        const std::string id = !t.slots.empty() ? t.playerIds[0] : t.offlineId;
        edit->key = {perm::HolderKind::User, id};
        edit->targetType = "user";
        edit->targetId = id;
        edit->targetName = UserDisplay(p, ctx, id);
        return true;
    }
    const std::string name = Lowered(ctx.texts[0]);
    if (!perm::IsValidGroupName(name)) {
        *refusal = "'" + ctx.texts[0] + "' is not a valid group name.";
        return false;
    }
    edit->key = {perm::HolderKind::Group, name};
    edit->targetType = "group";
    edit->targetId = name;
    edit->targetName = name;
    return true;
}

}  // namespace coop::commands::mv

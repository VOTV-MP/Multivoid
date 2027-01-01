// coop/commands/moderation_commands.cpp -- see coop/commands/moderation_commands.h.
//
// Every handler answers "There is no hosted session." first when the ports say none runs. A
// result a root does not map to a line of its own (a result the guarded path does not expect, or
// a teleport's Failed) is answered "Could not <verb> <who> (<result>)." so a report can be read.

#include "coop/commands/moderation_commands.h"

#include "coop/commands/command_dispatcher.h"
#include "coop/moderation/bring_limit.h"
#include "moderation_command_parts.h"

#include <cstdint>
#include <string>
#include <utility>

namespace coop::commands::moderation {
namespace {

using coop::moderation::ModResult;
using coop::moderation::TeleportEnd;

TeleportEnd EndOf(const PlayerView& v) {
    return {v.slot, static_cast<uint16_t>(v.playerNo), v.generation};
}

// The typed reason, else the verb's default: the text the command line names in the record.
std::string ReasonOrDefault(const std::string& reason, const char* fallback) {
    return reason.empty() ? std::string(fallback) : reason;
}

Handler KickHandler(const Ports& p) {
    return [p](Context& ctx) {
        if (!p.hosted()) { ctx.Reply(kNoSession); return; }
        std::string by;
        if (!MakerOf(ctx, &by)) return;
        const PlayerView* v = TargetView(ctx, 0);
        if (v == nullptr) { ctx.Reply("Could not find that player."); return; }
        const std::string reason = ReasonText(ctx, 1);
        const ModResult r = p.kick(TokenOf(*v), reason.c_str(), by.c_str());
        switch (r) {
            case ModResult::Done:
                ctx.Reply("Kicked " + v->nick + ".");
                NotifyOthers(p.notify, ctx, "kicked", v->nick, reason);
                Record(p.log, ctx, v->playerId, v->nick,
                       "/kick " + IdOrUnproved(v->playerId) + " " +
                           ReasonOrDefault(reason, coop::moderation::kKickDefaultReason));
                break;
            case ModResult::Gone: ctx.Reply(v->nick + " already left."); break;
            case ModResult::NoSession: ctx.Reply(kNoSession); break;
            default: ctx.Reply(Unmapped("kick", v->nick, r)); break;
        }
    };
}

// /ban bans the id and the real address; /banid the id only.
Handler BanHandler(const Ports& p, bool byAddress) {
    return [p, byAddress](Context& ctx) {
        if (!p.hosted()) { ctx.Reply(kNoSession); return; }
        std::string by;
        if (!MakerOf(ctx, &by)) return;
        const TargetResult& t = ctx.targets[0];
        const std::string reason = ReasonText(ctx, 1);
        if (t.offline) {
            const std::string recorded = p.recordNick(t.offlineId);
            const std::string who = recorded.empty() ? ShortId(t.offlineId) : recorded;
            const ModResult r = p.banOffline(t.offlineId.c_str(), reason.c_str(), byAddress, by.c_str());
            switch (r) {
                case ModResult::Done:
                    ctx.Reply("Banned " + who + " (offline).");
                    NotifyOthers(p.notify, ctx, "banned", who, reason);
                    Record(p.log, ctx, t.offlineId, recorded,
                           std::string(byAddress ? "/ban " : "/banid ") + t.offlineId + " " +
                               ReasonOrDefault(reason, coop::moderation::kBanDefaultReason));
                    break;
                case ModResult::HostsRecord: ctx.Reply(kHostsRecord); break;
                case ModResult::NoSession: ctx.Reply(kNoSession); break;
                default: ctx.Reply(Unmapped("ban", who, r)); break;
            }
            return;
        }
        const PlayerView* v = TargetView(ctx, 0);
        if (v == nullptr) { ctx.Reply("Could not find that player."); return; }
        const ModResult r = p.ban(TokenOf(*v), reason.c_str(), byAddress, by.c_str());
        switch (r) {
            case ModResult::Done:
                ctx.Reply("Banned " + v->nick + " (" + ShortId(v->playerId) + ").");
                NotifyOthers(p.notify, ctx, "banned", v->nick, reason);
                Record(p.log, ctx, v->playerId, v->nick,
                       std::string(byAddress ? "/ban " : "/banid ") + v->playerId + " " +
                           ReasonOrDefault(reason, coop::moderation::kBanDefaultReason));
                break;
            case ModResult::NoId: ctx.Reply(v->nick + "'s identity is not proved yet."); break;
            case ModResult::Gone: ctx.Reply(v->nick + " already left."); break;
            case ModResult::HostsRecord: ctx.Reply(kHostsRecord); break;
            case ModResult::NoSession: ctx.Reply(kNoSession); break;
            default: ctx.Reply(Unmapped("ban", v->nick, r)); break;
        }
    };
}

Handler UnbanHandler(const Ports& p) {
    return [p](Context& ctx) {
        if (!p.hosted()) { ctx.Reply(kNoSession); return; }
        std::string by;
        if (!MakerOf(ctx, &by)) return;
        std::string word = ctx.texts[0];
        for (char& c : word)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
        if (!IsHexPrefix(word)) { ctx.Reply("Give 8 to 32 characters of a player id."); return; }
        const std::vector<std::string> ids = p.idsWithPrefix(word);
        if (ids.empty()) { ctx.Reply("No ban matches " + word + "."); return; }
        if (ids.size() > 1) {
            ctx.Reply(std::to_string(ids.size()) + " bans match " + word + "; give more of the id.");
            return;
        }
        const std::string id8 = ShortId(ids[0]);
        const ModResult r = p.unban(ids[0].c_str(), by.c_str());
        switch (r) {
            case ModResult::Done:
                ctx.Reply("Unbanned " + id8 + ".");
                Record(p.log, ctx, ids[0], std::string(), "/unban " + ids[0]);
                break;
            case ModResult::NotBanned: ctx.Reply(id8 + " is not banned."); break;
            case ModResult::HostsRecord: ctx.Reply(kHostsRecord); break;
            case ModResult::NoSession: ctx.Reply(kNoSession); break;
            default: ctx.Reply(Unmapped("unban", id8, r)); break;
        }
    };
}

// The two players a teleport is between: the one named and the caller. False, with the refusal
// replied, when either is unknown or still joining: a world that is loading takes no move.
bool TeleportPair(Context& ctx, const PlayerView** named, const PlayerView** caller) {
    *named = TargetView(ctx, 0);
    if (*named == nullptr) { ctx.Reply("Could not find that player."); return false; }
    *caller = ViewOf(ctx.players, ctx.caller.slot);
    if (*caller == nullptr) { ctx.Reply("Could not find you."); return false; }
    if (!(*caller)->worldReady) { ctx.Reply("You are still joining."); return false; }
    if (!(*named)->worldReady) { ctx.Reply((*named)->nick + " is still joining."); return false; }
    return true;
}

// /tp: the caller goes to the player named.
Handler TpHandler(const Ports& p) {
    return [p](Context& ctx) {
        if (!p.hosted()) { ctx.Reply(kNoSession); return; }
        if (!p.cheatsOn("/tp")) { ctx.Reply(std::string(kCheatsOff)); return; }
        const PlayerView *v = nullptr, *caller = nullptr;
        if (!TeleportPair(ctx, &v, &caller)) return;
        const ModResult r = p.teleport(EndOf(*caller), EndOf(*v));
        switch (r) {
            case ModResult::Done:
                ctx.Reply("Teleported you to " + v->nick + ".");
                Record(p.log, ctx, v->playerId, v->nick, "/tp " + IdOrUnproved(v->playerId));
                break;
            case ModResult::Same: ctx.Reply("You are already there."); break;
            case ModResult::Seated: ctx.Reply("You are seated: get out first."); break;
            case ModResult::NoPosition: ctx.Reply(v->nick + " has no position yet."); break;
            case ModResult::Gone: ctx.Reply(v->nick + " already left."); break;
            case ModResult::NoSession: ctx.Reply(kNoSession); break;
            default: ctx.Reply(Unmapped("teleport", v->nick, r)); break;
        }
    };
}

// /tphere: the player named comes to the caller. They are told who brought them, and every other player reads of it,
// as anyone moved by another is never moved silently. A guest's place is the guest's own claim, so the verb judges it.
Handler TphereHandler(const Ports& p) {
    return [p](Context& ctx) {
        if (!p.hosted()) { ctx.Reply(kNoSession); return; }
        const PlayerView *v = nullptr, *caller = nullptr;
        if (!TeleportPair(ctx, &v, &caller)) return;
        const bool limited = !ctx.caller.isOperator && p.now != nullptr;
        const long long now = limited ? p.now() : 0;
        const long long ago = limited ? mod::bring_limit::TooSoon(v->playerId, now) : -1;
        if (ago >= 0) {
            ctx.Reply(v->nick + " was brought to somebody " + std::to_string(ago) + " s ago. Wait " +
                      std::to_string(mod::bring_limit::kGapSeconds - ago) + " s.");
            return;
        }
        coop::moderation::TeleportEnd to = EndOf(*caller);
        to.guestsClaim = !ctx.caller.isOperator;
        const ModResult r = p.teleport(EndOf(*v), to);
        switch (r) {
            case ModResult::Done: {
                if (limited) mod::bring_limit::Note(v->playerId, now);
                ctx.Reply("Teleported " + v->nick + " to you.");
                Caller moved;
                moved.slot = v->slot;
                moved.generation = v->generation;
                p.notify(moved, caller->nick + " brought you to them.");
                for (const PlayerView& other : ctx.players) {
                    if (other.slot == v->slot || other.slot == caller->slot) continue;
                    Caller also;
                    also.slot = other.slot;
                    also.generation = other.generation;
                    p.notify(also, caller->nick + " brought " + v->nick + " to them.");
                }
                Record(p.log, ctx, v->playerId, v->nick, "/tphere " + IdOrUnproved(v->playerId));
                break;
            }
            case ModResult::Same: ctx.Reply(v->nick + " is already here."); break;
            case ModResult::Seated: ctx.Reply(v->nick + " is seated: they get out first."); break;
            case ModResult::CallerSeated: ctx.Reply(std::string(kGetOutFirst)); break;
            case ModResult::NoFirmGround: ctx.Reply(std::string(kNoFirmGround)); break;
            case ModResult::NoPosition: ctx.Reply(v->nick + " has no position yet."); break;
            case ModResult::Gone: ctx.Reply(v->nick + " already left."); break;
            case ModResult::NoSession: ctx.Reply(kNoSession); break;
            default: ctx.Reply(Unmapped("teleport", v->nick, r)); break;
        }
    };
}

mod::cremate::ReplySeat SeatOf(const Caller& c) {
    mod::cremate::ReplySeat s;
    s.slot = c.slot;
    s.generation = c.generation;
    return s;
}

// The refusals each answer a line and do nothing. The trip's own end is told by the verb to the caller and to the same
// notify list this handler builds, so a client admin and the other admins hear what became of the target.
Handler CremateHandler(const Ports& p) {
    return [p](Context& ctx) {
        if (!p.hosted()) { ctx.Reply(kNoSession); return; }
        const PlayerView* v = TargetView(ctx, 0);
        if (v == nullptr) { ctx.Reply("Could not find that player."); return; }
        if (v->slot == ctx.caller.slot) { ctx.Reply("You cannot cremate yourself."); return; }
        if (!v->worldReady) { ctx.Reply(v->nick + " is still joining."); return; }
        mod::cremate::Order order;
        order.target = TokenOf(*v);
        order.targetNick = v->nick;
        order.targetId = v->playerId;
        const PlayerView* callerView = ViewOf(ctx.players, ctx.caller.slot);
        order.callerNick = callerView != nullptr ? callerView->nick : std::string("The host");
        order.byGuest = !ctx.caller.isOperator;
        order.caller = SeatOf(ctx.caller);
        order.stillMay = p.stillMay;
        // What the log keeps when the trip ends in the kick, where the kick command's own record is its command line.
        order.kickRecord = ActionOf(ctx, v->playerId, v->nick, "/cremate " + IdOrUnproved(v->playerId) + " (kicked)");
        for (const Caller& to : NotifyRecipients(ctx)) order.told.push_back(SeatOf(to));
        using mod::cremate::Result;
        mod::cremate::Holder holder;
        switch (p.cremate(order, holder)) {
            case Result::Started:
                ctx.Reply("Sending " + v->nick + " to the crematorium.");
                NotifyOthers(p.notify, ctx, "is sending", v->nick + " to the crematorium.", std::string());
                Record(p.log, ctx, v->playerId, v->nick, "/cremate " + IdOrUnproved(v->playerId));
                break;
            case Result::Gone: ctx.Reply(v->nick + " already left."); break;
            case Result::NoSession: ctx.Reply(kNoSession); break;
            case Result::Joining: ctx.Reply(v->nick + " is still joining."); break;
            case Result::NotAlive: ctx.Reply(v->nick + " is not alive."); break;
            case Result::Busy: ctx.Reply(v->nick + " is already on the way to the crematorium."); break;
            case Result::NoCremator: ctx.Reply("No crematorium is loaded."); break;
            case Result::CrematorBusy:
                ctx.Reply((holder.landed ? "The crematorium is busy with " : "The crematorium is waiting for ") +
                          holder.nick + ".");
                break;
            case Result::NotWatched: ctx.Reply("The cremator cannot be watched yet."); break;
            case Result::DoorStuck: ctx.Reply("The cremator's door would not open."); break;
            case Result::NotSent: ctx.Reply("Could not send " + v->nick + " to the crematorium."); break;
        }
    };
}

// /lightning: one to ten strikes at a player (coop/moderation/lightning). The target and every other player read who
// strikes whom, as anyone struck by another is never struck silently.
Handler LightningHandler(const Ports& p) {
    return [p](Context& ctx) {
        if (!p.hosted()) { ctx.Reply(kNoSession); return; }
        if (!p.cheatsOn("/lightning")) { ctx.Reply(std::string(kCheatsOff)); return; }
        const PlayerView* v = TargetView(ctx, 0);
        if (v == nullptr) { ctx.Reply("Could not find that player."); return; }
        if (!v->worldReady) { ctx.Reply(v->nick + " is still joining."); return; }
        const long long count = ctx.given[1] ? ctx.integers[1] : 1;
        if (count < 1 || count > mod::lightning::kMost) { ctx.Reply("Give 1 to 10 strikes."); return; }
        using mod::lightning::Result;
        switch (p.strike(TokenOf(*v), static_cast<int>(count))) {
            case Result::Started: {
                const std::string times = count > 1 ? " " + std::to_string(count) + " times" : std::string();
                ctx.Reply("Striking " + v->nick + " with lightning" + times + ".");
                const PlayerView* callerView = ViewOf(ctx.players, ctx.caller.slot);
                const std::string by = callerView != nullptr ? callerView->nick : std::string("The host");
                for (const PlayerView& other : ctx.players) {
                    if (other.slot == ctx.caller.slot) continue;
                    Caller to;
                    to.slot = other.slot;
                    to.generation = other.generation;
                    p.notify(to, by + " strikes " + (other.slot == v->slot ? std::string("you") : v->nick) +
                                     " with lightning.");
                }
                Record(p.log, ctx, v->playerId, v->nick,
                       "/lightning " + IdOrUnproved(v->playerId) + " " + std::to_string(count));
                break;
            }
            case Result::Gone: ctx.Reply(v->nick + " already left."); break;
            case Result::NoSession: ctx.Reply(kNoSession); break;
            case Result::Joining: ctx.Reply(v->nick + " is still joining."); break;
            case Result::NotHere: ctx.Reply(v->nick + " is not in this world now."); break;
            case Result::NotAlive: ctx.Reply(v->nick + " is not alive."); break;
            case Result::Busy: ctx.Reply(v->nick + " is already being struck."); break;
            case Result::NoStrike: ctx.Reply("The game made no lightning."); break;
        }
    };
}

CommandSpec KickSpec(const Ports& p) {
    CommandSpec c;
    c.name = "kick";
    c.description = "Disconnects a player.";
    c.pastTense = "kicked";
    c.args = {{"who", ArgKind::Player, false, true}, {"reason", ArgKind::Rest, true}};
    c.qualifiers = {{"exempt", QualKind::Exempt}, {"notify", QualKind::Notify}};
    c.handler = KickHandler(p);
    return c;
}

// /ban and /banid share the node `multivoid.ban` and its three qualifiers; /ban registers first.
CommandSpec BanSpec(const Ports& p, bool byAddress) {
    CommandSpec c;
    c.name = byAddress ? "ban" : "banid";
    c.description = byAddress ? "Bans a player by id and, on a direct link, by address."
                              : "Bans a player by id only.";
    if (!byAddress) c.nodeOf = "multivoid.ban";
    c.pastTense = "banned";
    c.args = {{"who", ArgKind::PlayerOrId, false, true}, {"reason", ArgKind::Rest, true}};
    c.qualifiers = {{"offline", QualKind::GateOffline},
                    {"exempt", QualKind::Exempt},
                    {"notify", QualKind::Notify}};
    c.handler = BanHandler(p, byAddress);
    return c;
}

CommandSpec UnbanSpec(const Ports& p) {
    CommandSpec c;
    c.name = "unban";
    c.description = "Lifts a ban.";
    c.args = {{"id", ArgKind::Word, false}};
    c.handler = UnbanHandler(p);
    return c;
}

// /tp takes the caller to a player. Its node is `multivoid.tp`; `goto`, `tele`, `teleport` and
// `tp2p` name it too.
CommandSpec TpSpec(const Ports& p) {
    CommandSpec c;
    c.name = "tp";
    c.aliases = {{"goto", ""}, {"tele", ""}, {"teleport", ""}, {"tp2p", ""}};
    c.description = "Takes you to a player.";
    c.nodeDescription = "Teleport to any player (a trust grant: you arrive where they claim to be).";
    c.pastTense = "teleported";
    c.args = {{"who", ArgKind::Player, false}};
    c.handler = TpHandler(p);
    return c;
}

// /tphere brings a player to the caller. The host is never summoned, and a player holding
// `multivoid.tphere.exempt` explicitly cannot be (the /kick rule).
CommandSpec TphereSpec(const Ports& p) {
    CommandSpec c;
    c.name = "tphere";
    c.description = "Brings a player to you.";
    c.nodeDescription = "Bring any player to you (an admin grant: you move them to where you claim to be).";
    c.pastTense = "teleported";
    c.args = {{"who", ArgKind::Player, false, true}};
    c.qualifiers = {{"exempt", QualKind::Exempt}};
    c.handler = TphereHandler(p);
    return c;
}

// The caller need not be the console: a client admin holding multivoid.cremate may send a player, and a player holding
// multivoid.cremate.exempt may not be sent (the dispatcher's own refusal, before this handler). The reason is the act's
// own, so the command takes none. The burn ends in a kick, and multivoid.kick.exempt is not consulted: the description
// says so, since /help and the permission editor are where a node's holder reads what it does.
// MTA grants a right per function through its ACL (CAccessControlListRight.h) and a kill never disconnects; the
// per-target exempt node has no MTA analogue, it is LuckPerms' qualifier shape.
CommandSpec CremateSpec(const Ports& p) {
    CommandSpec c;
    c.name = "cremate";
    c.description = "Sends a player to the crematorium and kicks them after the burn; multivoid.cremate.exempt "
                    "protects, kick.exempt does not.";
    c.pastTense = "cremated";
    c.args = {{"who", ArgKind::Player, false, true}};
    c.qualifiers = {{"exempt", QualKind::Exempt}, {"notify", QualKind::Notify}};
    c.handler = CremateHandler(p);
    return c;
}

// A cheat, so the cheats right alone never gives its node (coop/cheats/cheat_rights). A player holding
// multivoid.lightning.exempt cannot be named by a friend. The handler tells every player, so there is no notify node.
CommandSpec LightningSpec(const Ports& p) {
    CommandSpec c;
    c.name = "lightning";
    c.description = "Strikes a player with lightning, up to 10 times.";
    c.pastTense = "struck";
    c.args = {{"who", ArgKind::Player, false, true}, {"count", ArgKind::Integer, true}};
    c.qualifiers = {{"exempt", QualKind::Exempt}};
    c.handler = LightningHandler(p);
    return c;
}

}  // namespace

bool Register(Registry& reg, const Ports& p) {
    return reg.Register(KickSpec(p), nullptr) && reg.Register(BanSpec(p, true), nullptr) &&
           reg.Register(BanSpec(p, false), nullptr) && reg.Register(UnbanSpec(p), nullptr) &&
           reg.Register(TpSpec(p), nullptr) && reg.Register(TphereSpec(p), nullptr) &&
           reg.Register(CremateSpec(p), nullptr) && reg.Register(LightningSpec(p), nullptr);
}

}  // namespace coop::commands::moderation

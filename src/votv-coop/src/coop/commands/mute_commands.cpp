// coop/commands/mute_commands.cpp -- see coop/commands/mute_commands.h.
//
// Every handler answers "There is no hosted session." first when the ports say none runs. Replies are English
// lines, as the other commands' are; the muted player's own words come from their notice, in their language.

#include "coop/commands/mute_commands.h"

#include "coop/commands/command_dispatcher.h"
#include "coop/comms/mute_notice.h"
#include "coop/net/protocol.h"
#include "coop/text/name_filter.h"
#include "moderation_command_parts.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>

namespace coop::commands::mute {
namespace {

using coop::moderation::ModResult;
using moderation::IdOrUnproved;
using moderation::ShortId;
using Entry = coop::mute_list::Entry;

// The most a reply line carries: ReplyTo cuts a longer one without a word.
constexpr size_t kReplyBytes = sizeof(coop::net::CommandReplyPayload::text);

// A length as a reply words it, rounded up as the muted player's notice rounds it.
std::string SpanWords(long long seconds) {
    const long long held = seconds < 1 ? 1 : seconds > 0xFFFFFFFFLL ? 0xFFFFFFFFLL : seconds;
    const coop::mute_notice::TimeSpan span = coop::mute_notice::RoundUpSpan(static_cast<uint32_t>(held));
    const bool one = span.count == 1;
    const char* unit = span.unit == coop::mute_notice::Unit::Minutes ? "min"
                       : span.unit == coop::mute_notice::Unit::Hours ? (one ? "hour" : "hours")
                                                                     : (one ? "day" : "days");
    return std::to_string(span.count) + " " + unit;
}

// The records that still hold somebody at `now`.
std::vector<Entry> Held(const Ports& p, long long now) {
    std::vector<Entry> all = p.muted();
    all.erase(std::remove_if(all.begin(), all.end(),
                             [now](const Entry& e) { return e.untilUnix != 0 && now >= e.untilUnix; }),
              all.end());
    return all;
}

// What a reply that changed a mute adds when the file did not take the change: it lasts this session only.
std::string SessionOnly(const Ports& p) {
    return p.persisted() ? "" : " (for this session only: the mute file cannot be written)";
}

std::string NameOf(const Entry& e) { return e.nick[0] != '\0' ? std::string(e.nick) : ShortId(e.id); }

// "Bob (1a2b3c4d)"; a record with no nick is its short id alone.
std::string NameAndId(const Entry& e) {
    return e.nick[0] != '\0' ? std::string(e.nick) + " (" + ShortId(e.id) + ")" : ShortId(e.id);
}

// "<head><item>, <item>" as reply lines: an item goes on the line while it fits a reply's bytes, else a new line
// starts, so every item is said.
void SayList(Context& ctx, std::string head, const std::vector<std::string>& items) {
    std::string line = std::move(head);
    bool any = false;  // an item stands on `line`, or has stood on an earlier one
    for (const std::string& item : items) {
        const size_t comma = any ? 2 : 0;
        if (line.size() + comma + item.size() > kReplyBytes) {
            ctx.Reply(std::move(line));
            line = item;
        } else {
            if (any) line += ", ";
            line += item;
        }
        any = true;
    }
    ctx.Reply(std::move(line));
}

Handler MuteHandler(const Ports& p) {
    return [p](Context& ctx) {
        if (!p.hosted()) { ctx.Reply(kNoSession); return; }
        std::string by;
        if (!moderation::MakerOf(ctx, &by)) return;
        const TargetResult& t = ctx.targets[0];
        const PlayerView* v = nullptr;
        std::string id, recorded, who;
        if (t.offline) {
            id = t.offlineId;
            recorded = p.recordNick(id);
            who = recorded.empty() ? ShortId(id) : recorded;
        } else {
            v = moderation::TargetView(ctx, 0);
            if (v == nullptr) { ctx.Reply("Could not find that player."); return; }
            id = v->playerId;
            recorded = who = v->nick;
        }
        // By id, whatever word named the player.
        if (!id.empty() && id == ctx.caller.playerId) { ctx.Reply("You cannot mute yourself."); return; }

        const long long until = ctx.given[1] ? ctx.integers[1] : 0;  // none given, like `forever`: no end
        const std::string reason = moderation::ReasonText(ctx, 2);
        const ModResult r =
            v == nullptr ? p.muteOffline(id.c_str(), recorded.c_str(), until, reason.c_str(), by.c_str())
                         : p.mute(moderation::TokenOf(*v), until, reason.c_str(), by.c_str());
        switch (r) {
            case ModResult::Done: {
                const std::string line = "Muted " + who +
                                         (until == 0 ? std::string(" until someone lifts it")
                                                     : " for " + SpanWords(until - p.now()));
                ctx.Reply(line + SessionOnly(p) + ".");
                moderation::NotifyOthers(p.notify, ctx, "muted", who, reason);
                // The command line that does the same: the end as its epoch second.
                std::string record = "/mute " + IdOrUnproved(id) + " " +
                                     (until == 0 ? std::string("forever") : std::to_string(until));
                if (!reason.empty()) record += " " + reason;
                moderation::Record(p.log, ctx, id, recorded, record);
                break;
            }
            case ModResult::NoId: ctx.Reply(who + "'s identity is not proved yet."); break;
            case ModResult::Gone: ctx.Reply(who + " already left."); break;
            case ModResult::HostsRecord: ctx.Reply(moderation::kHostsRecord); break;
            case ModResult::NoSession: ctx.Reply(kNoSession); break;
            default: ctx.Reply(moderation::Unmapped("mute", who, r)); break;
        }
    };
}

// /unmute with no word: who is muted, and for how much longer.
void SayMuted(Context& ctx, const Ports& p) {
    const long long now = p.now();
    std::vector<std::string> items;
    for (const Entry& e : Held(p, now)) {
        const std::string end = e.untilUnix == 0 ? std::string("no end") : SpanWords(e.untilUnix - now) + " left";
        items.push_back(e.nick[0] != '\0' ? std::string(e.nick) + " (" + ShortId(e.id) + ", " + end + ")"
                                          : ShortId(e.id) + " (" + end + ")");
    }
    if (items.empty()) { ctx.Reply("Nobody is muted."); return; }
    SayList(ctx, "Muted: ", items);
}

// The records of the players `word` names by nick: a seated player's nick or the one on the record, whole or
// (`part`) in part; a whole word may also be a seated player's `#<n>`. `seatedName`, when given, takes the nick of
// a seated player so named, and then the word means that player alone: a record of somebody away with the same nick
// is not named by it.
std::vector<Entry> ByName(const Context& ctx, const std::vector<Entry>& held, const std::string& word, bool part,
                          std::string* seatedName) {
    const std::u32string needle = coop::text::FoldForMatch(word);
    const auto names = [&](std::string_view nick) {
        if (needle.empty()) return false;  // a failed fold would match every nick that failed too
        const std::u32string folded = coop::text::FoldForMatch(nick);
        return part ? folded.find(needle) != std::u32string::npos : folded == needle;
    };
    std::vector<std::string> seated;
    for (const PlayerView& v : ctx.players) {
        const bool numbered = !part && word == "#" + std::to_string(v.playerNo);
        if (!numbered && !names(v.nick)) continue;
        if (seatedName) *seatedName = v.nick;
        if (!v.playerId.empty()) seated.push_back(v.playerId);
    }
    std::vector<Entry> out;
    for (const Entry& e : held) {
        const bool bySeat = std::find(seated.begin(), seated.end(), std::string(e.id)) != seated.end();
        const bool seatTaken = seatedName && !seatedName->empty();
        if (bySeat || (!seatTaken && names(e.nick))) out.push_back(e);
    }
    return out;
}

// The records `word` names, by the first of these rules that names any: a whole nick (or a `#<n>`); 8 or more
// characters of a muted id; part of a nick, as /mute finds its player. The whole nick (or `#<n>`) of a seated
// player means that player, muted or not, as /mute stops there: no later rule looks for somebody else.
std::vector<Entry> Matches(const Context& ctx, const std::vector<Entry>& held, const std::string& word,
                           std::string* seatedName) {
    std::vector<Entry> out = ByName(ctx, held, word, false, seatedName);
    if (!out.empty() || !seatedName->empty()) return out;

    std::string prefix = word;
    for (char& c : prefix)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
    if (moderation::IsHexPrefix(prefix))
        for (const Entry& e : held)
            if (std::string_view(e.id).substr(0, prefix.size()) == prefix) out.push_back(e);
    if (!out.empty() || word.rfind('#', 0) == 0) return out;  // a `#` word is a player number and nothing else
    return ByName(ctx, held, word, true, nullptr);
}

Handler UnmuteHandler(const Ports& p) {
    return [p](Context& ctx) {
        if (!p.hosted()) { ctx.Reply(kNoSession); return; }
        if (!ctx.given[0]) { SayMuted(ctx, p); return; }
        std::string by;
        if (!moderation::MakerOf(ctx, &by)) return;
        const std::string word = ctx.texts[0];
        std::string seatedName;
        const std::vector<Entry> matches = Matches(ctx, Held(p, p.now()), word, &seatedName);
        if (matches.empty()) {
            // Somebody muted who left and whose nick another player now has is lifted by id: their ids are said.
            std::vector<std::string> away;
            if (!seatedName.empty())
                for (const Entry& e : Held(p, p.now()))
                    if (coop::text::FoldForMatch(e.nick) == coop::text::FoldForMatch(seatedName)) away.push_back(NameAndId(e));
            if (away.empty()) ctx.Reply((seatedName.empty() ? word : seatedName) + " is not muted.");
            else SayList(ctx, "The " + seatedName + " playing here is not muted. Muted and away, by id: ", away);
            return;
        }
        if (matches.size() > 1) {
            std::vector<std::string> items;
            for (const Entry& e : matches) items.push_back(NameAndId(e));
            SayList(ctx, "'" + word + "' names several muted players, give more of an id: ", items);
            return;
        }
        const Entry& e = matches[0];
        const std::string id = e.id;
        if (id == ctx.caller.playerId) { ctx.Reply("You cannot unmute yourself."); return; }
        const std::string who = NameOf(e);
        const ModResult r = p.unmute(id.c_str(), by.c_str());
        switch (r) {
            case ModResult::Done:
                ctx.Reply("Unmuted " + who + SessionOnly(p) + ".");
                moderation::Record(p.log, ctx, id, e.nick, "/unmute " + id);
                break;
            case ModResult::NotMuted: ctx.Reply(who + " is not muted."); break;
            case ModResult::HostsRecord: ctx.Reply(moderation::kHostsRecord); break;
            case ModResult::NoSession: ctx.Reply(kNoSession); break;
            default: ctx.Reply(moderation::Unmapped("unmute", who, r)); break;
        }
    };
}

CommandSpec MuteSpec(const Ports& p) {
    CommandSpec c;
    c.name = "mute";
    c.description = "Silences a player's chat and voice for everyone.";
    c.pastTense = "muted";
    c.args = {{"who", ArgKind::PlayerOrId, false, true},
              {"duration", ArgKind::Duration, true, false, true},
              {"reason", ArgKind::Rest, true}};
    c.qualifiers = {{"offline", QualKind::GateOffline},
                    {"exempt", QualKind::Exempt},
                    {"notify", QualKind::Notify}};
    c.handler = MuteHandler(p);
    return c;
}

// The node is /mute's, and there is no `.offline`: it can only touch a record that exists.
CommandSpec UnmuteSpec(const Ports& p) {
    CommandSpec c;
    c.name = "unmute";
    c.description = "Lifts a mute, or lists who is muted.";
    c.nodeOf = "multivoid.mute";
    c.args = {{"who", ArgKind::Muted, true}};
    c.handler = UnmuteHandler(p);
    return c;
}

}  // namespace

bool Register(Registry& reg, const Ports& p) {
    return reg.Register(MuteSpec(p), nullptr) && reg.Register(UnmuteSpec(p), nullptr);
}

}  // namespace coop::commands::mute

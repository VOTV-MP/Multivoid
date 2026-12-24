// coop/commands/moderation_command_parts.cpp -- see moderation_command_parts.h.

#include "moderation_command_parts.h"

#include "coop/commands/action_source.h"
#include "coop/text/name_filter.h"
#include "coop/text/utf8_codec.h"

#include <algorithm>
#include <cstdint>

namespace coop::commands::moderation {
namespace {

using coop::moderation::ModResult;

const char* ResultName(ModResult r) {
    switch (r) {
        case ModResult::Done: return "Done";
        case ModResult::NoSession: return "NoSession";
        case ModResult::Gone: return "Gone";
        case ModResult::NoId: return "NoId";
        case ModResult::NotBanned: return "NotBanned";
        case ModResult::Failed: return "Failed";
        case ModResult::Same: return "Same";
        case ModResult::NoPosition: return "NoPosition";
        case ModResult::Seated: return "Seated";
        case ModResult::NotMuted: return "NotMuted";
        case ModResult::HostsRecord: return "HostsRecord";
        case ModResult::CallerSeated: return "CallerSeated";
        case ModResult::NoFirmGround: return "NoFirmGround";
    }
    return "?";
}

}  // namespace

std::string ShortId(const std::string& id) { return id.substr(0, 8); }

bool MakerOf(Context& ctx, std::string* by) {
    by->clear();
    if (ctx.caller.isOperator) return true;
    if (ctx.caller.playerId.empty()) {
        ctx.Reply("Your identity is not proved yet.");
        return false;
    }
    *by = ctx.caller.playerId;
    return true;
}

bool IsHexPrefix(const std::string& s) {
    if (s.size() < 8 || s.size() > 32) return false;
    return std::all_of(s.begin(), s.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
}

std::string Unmapped(const char* verb, const std::string& who, ModResult r) {
    return std::string("Could not ") + verb + " " + who + " (" + ResultName(r) + ").";
}

const PlayerView* ViewOf(const std::vector<PlayerView>& players, int slot) {
    for (const PlayerView& v : players)
        if (v.slot == slot) return &v;
    return nullptr;
}

coop::moderation::PlayerToken TokenOf(const PlayerView& v) {
    return coop::moderation::TokenFor(v.slot, static_cast<uint16_t>(v.playerNo), v.generation);
}

const PlayerView* TargetView(const Context& ctx, size_t arg) {
    const TargetResult& t = ctx.targets[arg];
    return t.slots.empty() ? nullptr : ViewOf(ctx.players, t.slots[0]);
}

// A reason is shown to people as a name is: what a name may not hold, a reason may not either.
std::string ReasonText(const Context& ctx, size_t arg) {
    if (!ctx.given[arg]) return std::string();
    const std::wstring wide = coop::text::FromUtf8Lossy(ctx.texts[arg].data(), ctx.texts[arg].size());
    return coop::text::ToUtf8(coop::text::FilterNameChars(wide));
}

std::string IdOrUnproved(const std::string& id) { return id.empty() ? "unproved" : id; }

// MTA's verbs log a prose line each
// (reference/mtasa-blue/Server/mods/deathmatch/logic/CStaticFunctionDefinitions.cpp:11915-11919,
// 12050-12054: target, actor, reason; UNBAN the actor only, :12238); ours keeps LuckPerms' action
// record, the description being the command line, so the one log reads in one grammar with `/mv`'s.
// Called after the verb's outcome is known, only for the outcomes that acted.
coop::permissions::Action ActionOf(const Context& ctx, const std::string& targetId, const std::string& targetName,
                                   const std::string& description) {
    coop::permissions::Action a;
    FillSource(ctx, a);
    a.targetType = "user";
    a.targetId = targetId;
    a.targetName = targetName;
    a.description = description;
    return a;
}

void Record(RecordFn log, const Context& ctx, const std::string& targetId, const std::string& targetName,
            const std::string& description) {
    if (!log) return;
    log(ActionOf(ctx, targetId, targetName, description));
}

std::vector<Caller> NotifyRecipients(const Context& ctx) {
    std::vector<Caller> out;
    for (const PlayerView& v : ctx.players) {
        if (std::find(ctx.notifySlots.begin(), ctx.notifySlots.end(), v.slot) == ctx.notifySlots.end())
            continue;
        Caller to;
        to.slot = v.slot;
        to.generation = v.generation;
        out.push_back(to);
    }
    if (ctx.caller.slot > 0) {
        Caller host;
        host.slot = 0;
        host.isOperator = true;
        out.push_back(host);
    }
    return out;
}

void NotifyOthers(NotifyFn notify, const Context& ctx, const char* verb, const std::string& target,
                  const std::string& reason) {
    const PlayerView* caller = ViewOf(ctx.players, ctx.caller.slot);
    std::string line = (caller != nullptr ? caller->nick : std::string("Someone")) + " " + verb + " " + target;
    if (!reason.empty()) line += ": " + reason;
    for (const Caller& to : NotifyRecipients(ctx)) notify(to, line);
}

}  // namespace coop::commands::moderation

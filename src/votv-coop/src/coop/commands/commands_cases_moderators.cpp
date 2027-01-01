// coop/commands/commands_cases_moderators.cpp -- nobody but the host acts on a moderator: every verb with an Exempt
// qualifier refuses a guest before its own port, seated target or absent, the registry refuses a verb that spares
// the host and has no Exempt, and a crematorium order carries the target's proved id. Who is a moderator is
// coop/permissions/moderators; here the policy says. Called from RunSelftest.

#include "coop/commands/command_dispatcher.h"
#include "coop/commands/command_registry.h"
#include "coop/commands/commands_selftest.h"
#include "coop/commands/moderation_commands.h"
#include "coop/commands/mute_commands.h"

#include <string>
#include <string_view>
#include <vector>

namespace coop::commands {
namespace {

using coop::moderation::ModResult;
using coop::moderation::PlayerToken;

int& Calls() {
    static int calls = 0;
    return calls;
}

std::string& OrderTarget() {
    static std::string id;
    return id;
}

std::string Id(char c) { return std::string(32, c); }

ModResult Took() {
    ++Calls();
    return ModResult::Done;
}

moderation::Ports ModerationPorts() {
    moderation::Ports p;
    p.kick = [](const PlayerToken&, const char*, const char*) { return Took(); };
    p.ban = [](const PlayerToken&, const char*, bool, const char*) { return Took(); };
    p.banOffline = [](const char*, const char*, bool, const char*) { return Took(); };
    p.teleport = [](const coop::moderation::TeleportEnd&, const coop::moderation::TeleportEnd&) { return Took(); };
    p.cremate = [](const coop::moderation::cremate::Order& order, coop::moderation::cremate::Holder&) {
        ++Calls();
        OrderTarget() = order.targetId;
        return coop::moderation::cremate::Result::Started;
    };
    p.hosted = [] { return true; };
    p.cheatsOn = [](const char*) { return true; };
    p.recordNick = [](std::string_view) { return std::string(); };
    p.notify = [](const Caller&, std::string_view) {};
    return p;
}

mute::Ports MutePorts() {
    mute::Ports p;
    p.mute = [](const PlayerToken&, long long, const char*, const char*) { return Took(); };
    p.muteOffline = [](const char*, const char*, long long, const char*, const char*) { return Took(); };
    p.persisted = [] { return true; };
    p.now = [] { return 1000000LL; };
    p.hosted = [] { return true; };
    p.recordNick = [](std::string_view) { return std::string(); };
    p.notify = [](const Caller&, std::string_view) {};
    return p;
}

// The host, Bob, Cy and Dee. Cy and the absent `e` are moderators; so is Bob, who calls.
std::vector<PlayerView> Seated() {
    std::vector<PlayerView> out;
    const char* const nicks[] = {"Host", "Bob", "Cy", "Dee"};
    for (int slot = 0; slot < 4; ++slot) {
        PlayerView v;
        v.slot = slot;
        v.playerNo = static_cast<unsigned>(slot + 1);
        v.nick = nicks[slot];
        v.playerId = Id(static_cast<char>('a' + slot));
        v.generation = static_cast<uint32_t>(slot + 4);
        v.worldReady = true;
        out.push_back(std::move(v));
    }
    return out;
}

bool Guarded(std::string_view id) { return id == Id('b') || id == Id('c') || id == Id('e'); }

Policy ModeratorPolicy() {
    Policy p;
    p.check = [](const Caller&, std::string_view, bool) { return true; };
    p.isExplicit = [](std::string_view, std::string_view) { return false; };
    p.known = [](std::string_view) { return true; };
    p.nowSeconds = [] { return 1000000LL; };
    p.guarded = &Guarded;
    return p;
}

DispatchResult Run(const Registry& reg, const Caller& who, const std::string& line,
                   const Policy& policy = ModeratorPolicy()) {
    Calls() = 0;
    return Dispatch(reg, who, line, Seated(), policy);
}

bool Refused(const DispatchResult& r, const std::string& line) {
    return !r.ran && r.replies.size() == 1 && r.replies[0] == line && Calls() == 0;
}

}  // namespace

void ModeratorStepCases(Checker& check) {
    Registry reg;
    check(moderation::Register(reg, ModerationPorts()) && mute::Register(reg, MutePorts()),
          "moderator step: the moderation and mute roots register");
    const Caller console{0, 0, true};
    Caller bob{1, 5, false};
    bob.playerId = Id('b');
    const std::string eve = Id('e');
    const std::string cyRefused = "Cy helps the host run this game: only the host can do that.";
    const std::string eveRefused = "eeeeeeee helps the host run this game: only the host can do that.";

    for (const char* verb : {"kick", "ban", "banid", "mute", "tphere", "cremate"}) {
        const std::string line = std::string(verb) + " Cy";
        check(Refused(Run(reg, bob, line), cyRefused), "moderator step: a guest does not act on a moderator");
        check(Run(reg, console, line).ran && Calls() == 1, "moderator step: the host does");
        check(Run(reg, bob, std::string(verb) + " Dee").ran && Calls() == 1,
              "moderator step: a guest acts on another player");
    }
    for (const char* verb : {"ban", "banid", "mute"})
        check(Refused(Run(reg, bob, std::string(verb) + " " + eve), eveRefused),
              "moderator step: nor on a moderator who is not here");
    check(Run(reg, bob, "tp Cy").ran && Calls() == 1,
          "moderator step: a verb that does not act on the target is not held");
    {
        const DispatchResult r = Run(reg, bob, "mute Bob");
        check(r.ran && r.replies.size() == 1 && r.replies[0] == "You cannot mute yourself.",
              "moderator step: the caller's own seat is not a target of it");
    }
    {
        Policy none = ModeratorPolicy();
        none.guarded = nullptr;
        check(Refused(Run(reg, bob, "kick Dee", none), "Dee's identity is not proved yet."),
              "moderator step: a policy that cannot say refuses");
        std::vector<PlayerView> unproved = Seated();
        unproved[3].playerId.clear();
        Calls() = 0;
        const DispatchResult r = Dispatch(reg, bob, "kick #4", unproved, ModeratorPolicy());
        check(Refused(r, "Dee's identity is not proved yet."), "moderator step: a target with no proved id is refused");
    }
    Run(reg, bob, "cremate Dee");
    check(OrderTarget() == Id('d'), "moderator step: the crematorium order carries the target's proved id");

    // A verb that spares the host and forgets the Exempt qualifier cannot be registered.
    {
        CommandSpec c;
        c.name = "poke";
        c.description = "Pokes a player.";
        c.pastTense = "poked";
        c.args = {{"who", ArgKind::Player, false, true}};
        c.handler = [](Context&) {};
        Registry bare;
        std::string why;
        check(!bare.Register(c, &why) && why.find("needs an Exempt qualifier") != std::string::npos,
              "moderator step: a notHost target with no Exempt qualifier is refused at registration");
        c.qualifiers = {{"exempt", QualKind::Exempt}};
        check(bare.Register(c, nullptr), "moderator step: with the qualifier it registers");
    }
    OrderTarget().clear();
}

}  // namespace coop::commands

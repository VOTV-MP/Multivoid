// coop/commands/commands_cases_bring.cpp -- the limit on a guest's /tphere (coop/moderation/bring_limit) as the
// command answers it, and the reason a moderation command passes on (ReasonText): the name filter's and nothing
// else. Fake ports with a clock the cases set. Called from RunSelftest.

#include "coop/commands/command_dispatcher.h"
#include "coop/commands/command_registry.h"
#include "coop/commands/commands_selftest.h"
#include "coop/commands/moderation_commands.h"
#include "coop/moderation/bring_limit.h"

#include <string>
#include <string_view>
#include <vector>

namespace coop::commands {
namespace {

using coop::moderation::ModResult;
using coop::moderation::PlayerToken;

struct Got {
    long long now = 1000;
    ModResult teleport = ModResult::Done;
    int teleports = 0;
    std::string reason;
};

Got& G() {
    static Got got;
    return got;
}

std::string Id(char c) { return std::string(32, c); }

moderation::Ports MakePorts() {
    moderation::Ports p;
    p.kick = [](const PlayerToken&, const char* reason, const char*) {
        G().reason = reason;
        return ModResult::Done;
    };
    p.teleport = [](const coop::moderation::TeleportEnd&, const coop::moderation::TeleportEnd&) {
        ++G().teleports;
        return G().teleport;
    };
    p.hosted = [] { return true; };
    p.now = [] { return G().now; };
    p.notify = [](const Caller&, std::string_view) {};
    return p;
}

// The host, Bob, Cy and Dee.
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

Policy AllHeld() {
    Policy p;
    p.check = [](const Caller&, std::string_view, bool) { return true; };
    p.isExplicit = [](std::string_view, std::string_view) { return false; };
    p.guarded = [](std::string_view) { return false; };
    return p;
}

// `line` at second `now`: its first reply.
std::string At(const Registry& reg, long long now, const Caller& who, const std::string& line) {
    G().now = now;
    G().teleports = 0;
    const DispatchResult r = Dispatch(reg, who, line, Seated(), AllHeld());
    return r.replies.empty() ? std::string() : r.replies[0];
}

}  // namespace

void BringCases(Checker& check) {
    coop::moderation::bring_limit::OnDisconnect();
    G() = Got{};
    Registry reg;
    check(moderation::Register(reg, MakePorts()), "bring: the moderation roots register");
    const Caller console{0, 0, true};
    Caller bob{1, 5, false};
    bob.playerId = Id('b');
    Caller dee{3, 7, false};
    dee.playerId = Id('d');
    const std::string done = "Teleported Cy to you.";

    check(At(reg, 1000, bob, "tphere Cy") == done && G().teleports == 1, "bring: a guest brings a player");
    check(At(reg, 1000, dee, "tphere Cy") == "Cy was brought to somebody 0 s ago. Wait 30 s." && G().teleports == 0,
          "bring: another guest waits for the same target, from the first second");
    check(At(reg, 1029, bob, "tphere Cy") == "Cy was brought to somebody 29 s ago. Wait 1 s." && G().teleports == 0,
          "bring: still at 29 s");
    check(At(reg, 1029, bob, "tphere Dee") == "Teleported Dee to you.", "bring: another target is not held back");
    check(At(reg, 1030, dee, "tphere Cy") == done && G().teleports == 1, "bring: at 30 s again");
    check(At(reg, 1040, console, "tphere Cy") == done, "bring: the host has no limit");
    check(At(reg, 1045, bob, "tphere Cy") == "Cy was brought to somebody 15 s ago. Wait 15 s.",
          "bring: and the host's brings are not counted");
    G().teleport = ModResult::Seated;
    At(reg, 2000, bob, "tphere Cy");
    G().teleport = ModResult::Done;
    check(At(reg, 2000, dee, "tphere Cy") == done, "bring: one that did not happen counts for nothing");
    coop::moderation::bring_limit::OnDisconnect();
    check(At(reg, 2001, bob, "tphere Cy") == done, "bring: a session's end forgets");

    // The reason: what a name may not hold is dropped, the letters of a right-to-left language stay.
    At(reg, 3000, console, "kick Cy a\xE2\x80\xAE" "b\xE2\x80\x8F" "c\xE2\x80\x8D" "d");
    check(G().reason == "abcd", "reason: an override, a mark and a joiner are dropped");
    At(reg, 3000, console, "kick Cy \xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D");
    check(G().reason == "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D", "reason: the letters of a right-to-left language stay");
    At(reg, 3000, console, "kick Cy \xE2\x80\xAE\xE2\x80\x8B");
    check(G().reason.empty(), "reason: one of nothing but hidden characters is no reason");

    coop::moderation::bring_limit::OnDisconnect();
    G() = Got{};
}

}  // namespace coop::commands

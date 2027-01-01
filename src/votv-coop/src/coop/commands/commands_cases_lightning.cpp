// coop/commands/commands_cases_lightning.cpp -- the cases of /lightning (coop/commands/moderation_commands): each
// refusal, the count and its bounds, who reads what, the record, the exempt holder and who may run it. Fake ports that
// record into statics local to this file. Called from RunSelftest.

#include "coop/cheats/cheat_rights.h"
#include "coop/commands/command_dispatcher.h"
#include "coop/commands/command_registry.h"
#include "coop/commands/commands_selftest.h"
#include "coop/commands/moderation_commands.h"
#include "coop/permissions/action_log.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace coop::commands {
namespace {

using coop::moderation::PlayerToken;
using Result = coop::moderation::lightning::Result;
using Told = std::pair<int, std::string>;

struct Rec {
    bool hosted = true;
    bool cheatsOn = true;
    Result result = Result::Started;
    int calls = 0;
    PlayerToken token;
    int count = 0;
    std::string asked;  // the verb the cheats switch was asked for
    std::vector<Told> told;
    std::vector<uint32_t> toldGeneration;
    std::vector<coop::permissions::Action> logged;
};
Rec g_rec;

Result Strike(const PlayerToken& t, int count) {
    ++g_rec.calls;
    g_rec.token = t;
    g_rec.count = count;
    return g_rec.result;
}
bool Hosted() { return g_rec.hosted; }
bool CheatsOn(const char* verb) {
    g_rec.asked = verb;
    return g_rec.cheatsOn;
}
void Notify(const Caller& to, std::string_view line) {
    g_rec.told.emplace_back(to.slot, std::string(line));
    g_rec.toldGeneration.push_back(to.generation);
}
void Log(const coop::permissions::Action& a) { g_rec.logged.push_back(a); }

std::string Id(char c) { return std::string(32, c); }

PlayerView Seat(int slot, unsigned no, const char* nick, char id, uint32_t generation, bool worldReady) {
    PlayerView v;
    v.slot = slot;
    v.playerNo = no;
    v.nick = nick;
    v.playerId = Id(id);
    v.generation = generation;
    v.worldReady = worldReady;
    return v;
}

// The host, Bob, Cy (still joining) and Dee.
std::vector<PlayerView> Seated() {
    return {Seat(0, 1, "Host", 'a', 0, true), Seat(1, 2, "Bob", 'b', 7, true), Seat(2, 5, "Cy", 'c', 9, false),
            Seat(3, 6, "Dee", 'd', 4, true)};
}

bool AllowAll(const Caller&, std::string_view, bool) { return true; }
bool DenyAll(const Caller&, std::string_view, bool) { return false; }
// A guest the host gave the cheats right and nothing else: every node answers its default under it.
bool CheatsRightAlone(const Caller&, std::string_view node, bool defaultGranted) {
    return coop::cheats::rights::DefaultUnderCheats(node, true, defaultGranted);
}
bool HoldsAll(std::string_view, std::string_view, bool) { return true; }
bool ExplicitNobody(std::string_view, std::string_view) { return false; }
bool ExplicitDee(std::string_view id, std::string_view) { return id == Id('d'); }
bool GuardedNobody(std::string_view) { return false; }

Policy MakePolicy() {
    Policy p;
    p.check = &AllowAll;
    p.holds = &HoldsAll;  // everyone holds notify: a line sent for it would show beside the told lines
    p.isExplicit = &ExplicitNobody;
    p.guarded = &GuardedNobody;
    return p;
}

// `line` over fresh records, the strike port answering `result`.
DispatchResult Run(const Registry& reg, const Caller& who, const char* line, Result result = Result::Started,
                   const Policy& policy = MakePolicy()) {
    g_rec = Rec{};
    g_rec.result = result;
    return Dispatch(reg, who, line, Seated(), policy);
}

bool Said(const DispatchResult& r, const char* line) {
    return r.ran && r.replies.size() == 1 && r.replies[0] == line;
}

bool Refused(const DispatchResult& r, const char* line) {
    return !r.ran && r.replies.size() == 1 && r.replies[0] == line;
}

bool Recorded(const std::string& sourceName, const char* targetName, const std::string& description) {
    return g_rec.logged.size() == 1 && g_rec.logged[0].sourceName == sourceName &&
           g_rec.logged[0].targetName == targetName && g_rec.logged[0].description == description;
}

void RefusalCases(Checker& check, const Registry& reg, const Caller& console, const Caller& bob) {
    const auto silent = [] { return g_rec.calls == 0 && g_rec.told.empty() && g_rec.logged.empty(); };
    g_rec = Rec{};
    g_rec.hosted = false;
    check(Said(Dispatch(reg, console, "lightning Dee", Seated(), MakePolicy()), "There is no hosted session.") &&
              silent(),
          "lightning: no hosted session strikes nobody");
    g_rec = Rec{};
    g_rec.cheatsOn = false;
    check(Said(Dispatch(reg, console, "lightning Dee", Seated(), MakePolicy()), "Cheats are off in this game.") &&
              g_rec.asked == "/lightning" && silent(),
          "lightning: with net.cheats off nobody is struck and the line says so");
    check(Refused(Run(reg, console, "lightning Zed"), "No player matches 'Zed'.") && silent(),
          "lightning: an unknown name strikes nobody");
    check(Said(Run(reg, console, "lightning Cy"), "Cy is still joining.") && silent(),
          "lightning: a player still joining is not struck");
    for (const char* line : {"lightning Dee 0", "lightning Dee 11", "lightning Dee -1"})
        check(Said(Run(reg, console, line), "Give 1 to 10 strikes.") && silent(),
              "lightning: a count outside 1 to 10 strikes nobody");
    check(Refused(Run(reg, console, "lightning Host"), "That is the host -- it cannot be struck.") && silent(),
          "lightning: the host is not struck");

    const struct { Result result; const char* reply; } answers[] = {
        {Result::Gone, "Dee already left."},
        {Result::NoSession, "There is no hosted session."},
        {Result::Joining, "Dee is still joining."},
        {Result::NotHere, "Dee is not in this world now."},
        {Result::NotAlive, "Dee is not alive."},
        {Result::Busy, "Dee is already being struck."},
        {Result::NoStrike, "The game made no lightning."},
    };
    for (const auto& a : answers)
        check(Said(Run(reg, bob, "lightning Dee", a.result), a.reply) && g_rec.calls == 1 && g_rec.told.empty() &&
                  g_rec.logged.empty(),
              "lightning: each refusal of the run is answered, tells nobody and records nothing");
}

void RunCases(Checker& check, const Registry& reg, const Caller& console, const Caller& bob) {
    check(Said(Run(reg, console, "lightning Bob"), "Striking Bob with lightning.") && g_rec.count == 1 &&
              g_rec.token.slot == 1 && g_rec.token.playerNo == 2 && g_rec.token.generation == 7 &&
              g_rec.asked == "/lightning",
          "lightning: one strike by default, at the named player's token");
    check(Said(Run(reg, console, "lightning Bob 3"), "Striking Bob with lightning 3 times.") && g_rec.count == 3 &&
              Recorded("Host", "Bob", "/lightning " + Id('b') + " 3"),
          "lightning: a count is handed to the run, said and recorded");
    check(Said(Run(reg, console, "lightning Bob 10"), "Striking Bob with lightning 10 times.") && g_rec.count == 10,
          "lightning: ten strikes are the most");
    check(Said(Run(reg, console, "lightning Dee"), "Striking Dee with lightning.") &&
              g_rec.told == std::vector<Told>{{1, "Host strikes Dee with lightning."},
                                              {2, "Host strikes Dee with lightning."},
                                              {3, "Host strikes you with lightning."}} &&
              g_rec.toldGeneration == std::vector<uint32_t>{7, 9, 4} &&
              Recorded("Host", "Dee", "/lightning " + Id('d') + " 1"),
          "lightning: the struck player and every other player read who strikes whom, once each");
    check(Said(Run(reg, bob, "lightning Dee"), "Striking Dee with lightning.") &&
              g_rec.told == std::vector<Told>{{0, "Bob strikes Dee with lightning."},
                                              {2, "Bob strikes Dee with lightning."},
                                              {3, "Bob strikes you with lightning."}} &&
              Recorded("Bob", "Dee", "/lightning " + Id('d') + " 1"),
          "lightning: a guest's strike is told to the host and the others under its name");
    check(Said(Run(reg, bob, "lightning Bob"), "Striking Bob with lightning.") &&
              g_rec.told == std::vector<Told>{{0, "Bob strikes Bob with lightning."},
                                              {2, "Bob strikes Bob with lightning."},
                                              {3, "Bob strikes Bob with lightning."}},
          "lightning: a guest who strikes itself reads the reply alone, the others who was struck");
}

void RightCases(Checker& check, const Registry& reg, const Caller& console, const Caller& bob) {
    const NodeDecl* node = reg.FindNode("multivoid.lightning");
    const NodeDecl* spare = reg.FindNode("multivoid.lightning.exempt");
    check(node != nullptr && spare != nullptr && !node->defaultGranted && !spare->defaultGranted,
          "lightning: its node and its exempt node exist and default to false");
    Policy deny = MakePolicy();
    deny.check = &DenyAll;
    check(Refused(Run(reg, bob, "lightning Dee", Result::Started, deny),
                  "The host has not given you this: strike players with lightning.") &&
              g_rec.calls == 0,
          "lightning: a guest without the node is refused before the run");
    Policy cheats = MakePolicy();
    cheats.check = &CheatsRightAlone;
    check(!Run(reg, bob, "lightning Dee", Result::Started, cheats).ran && g_rec.calls == 0,
          "lightning: the cheats right alone does not give it");
    Policy exempt = MakePolicy();
    exempt.isExplicit = &ExplicitDee;
    check(Refused(Run(reg, bob, "lightning Dee", Result::Started, exempt), "Dee cannot be struck.") &&
              g_rec.calls == 0,
          "lightning: an exempt holder is refused before the run");
    check(Said(Run(reg, console, "lightning Dee", Result::Started, exempt), "Striking Dee with lightning."),
          "lightning: the host passes the exempt node");
}

}  // namespace

void LightningCases(Checker& check) {
    Registry reg;
    coop::commands::moderation::Ports ports;
    ports.strike = &Strike;
    ports.hosted = &Hosted;
    ports.cheatsOn = &CheatsOn;
    ports.notify = &Notify;
    ports.log = &Log;
    if (!coop::commands::moderation::Register(reg, ports)) {
        check(false, "lightning: the moderation commands register");
        return;
    }
    const Caller console{0, 0, true};
    Caller bob;
    bob.slot = 1;
    bob.generation = 7;
    bob.playerId = Id('b');
    RefusalCases(check, reg, console, bob);
    RunCases(check, reg, console, bob);
    RightCases(check, reg, console, bob);
}

}  // namespace coop::commands

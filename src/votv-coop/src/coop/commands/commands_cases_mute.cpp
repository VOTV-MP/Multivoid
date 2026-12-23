// coop/commands/commands_cases_mute.cpp -- the cases of coop/commands/mute_commands.h: the replies of /mute
// and /unmute and what their ports receive, over fakes that record into statics local to this file, the word
// `forever`, and what completion offers of the muted. Called from RunSelftest.

#include "coop/commands/command_complete.h"
#include "coop/commands/command_dispatcher.h"
#include "coop/commands/command_registry.h"
#include "coop/commands/commands_selftest.h"
#include "coop/commands/moderation_commands.h"
#include "coop/commands/mute_commands.h"
#include "coop/net/protocol.h"

#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace coop::commands {
namespace {

using coop::moderation::ModResult;
using coop::moderation::PlayerToken;
using Entry = coop::mute_list::Entry;
using Told = std::pair<int, std::string>;

constexpr long long kNow = 1000000;

std::string Repeat(const char* s, int times) {
    std::string out;
    for (int i = 0; i < times; ++i) out += s;
    return out;
}

// What the fake ports received and what they answer.
struct MuteRec {
    bool hosted = true;
    bool persisted = true;
    ModResult result = ModResult::Done;
    std::vector<Entry> muted;
    std::string recordNick;  // what recordNick answers
    int calls = 0;           // the verbs, not the reads
    std::string verb, id, nick, reason, by;
    long long until = -1;
    PlayerToken token;
    std::vector<Told> told;
    std::vector<coop::permissions::Action> logged;
};

MuteRec& Rec() {
    static MuteRec rec;
    return rec;
}

ModResult FakeMute(const PlayerToken& t, long long until, const char* reason, const char* by) {
    Rec().calls++; Rec().verb = "mute"; Rec().token = t; Rec().until = until; Rec().reason = reason; Rec().by = by;
    return Rec().result;
}
ModResult FakeMuteOffline(const char* id, const char* nick, long long until, const char* reason, const char* by) {
    Rec().calls++; Rec().verb = "muteOffline"; Rec().id = id; Rec().nick = nick; Rec().until = until;
    Rec().reason = reason; Rec().by = by;
    return Rec().result;
}
ModResult FakeUnmute(const char* id, const char* by) {
    Rec().calls++; Rec().verb = "unmute"; Rec().id = id; Rec().by = by;
    return Rec().result;
}

mute::Ports FakePorts() {
    mute::Ports p;
    p.mute = &FakeMute;
    p.muteOffline = &FakeMuteOffline;
    p.unmute = &FakeUnmute;
    p.muted = [] { return Rec().muted; };
    p.persisted = [] { return Rec().persisted; };
    p.now = [] { return kNow; };
    p.hosted = [] { return Rec().hosted; };
    p.recordNick = [](std::string_view) { return Rec().recordNick; };
    p.notify = [](const Caller& to, std::string_view line) { Rec().told.emplace_back(to.slot, std::string(line)); };
    p.log = [](const coop::permissions::Action& a) { Rec().logged.push_back(a); };
    return p;
}

PlayerView Seat(int slot, unsigned no, const char* nick, const std::string& id, uint32_t generation) {
    PlayerView v;
    v.slot = slot;
    v.playerNo = no;
    v.nick = nick;
    v.playerId = id;
    v.generation = generation;
    v.worldReady = true;
    return v;
}

// The host, Bob, Cy and Dee.
std::vector<PlayerView> Seated() {
    return {Seat(0, 1, "Host", Repeat("a", 32), 0), Seat(1, 2, "Bob", Repeat("b", 32), 7),
            Seat(2, 5, "Cy", Repeat("c", 32), 9), Seat(3, 6, "Dee", Repeat("d", 32), 4)};
}

Policy MutePolicy() {
    Policy p;
    p.check = [](const Caller&, std::string_view, bool) { return true; };
    p.holds = [](std::string_view id, std::string_view, bool) { return id == Repeat("d", 32); };
    p.isExplicit = [](std::string_view, std::string_view) { return false; };
    p.guarded = [](std::string_view) { return false; };
    p.known = [](std::string_view) { return true; };
    p.nowSeconds = [] { return kNow; };
    return p;
}

Entry Record(const std::string& id, const std::string& nick, long long until) {
    Entry e;
    std::snprintf(e.id, sizeof(e.id), "%s", id.c_str());
    std::snprintf(e.nick, sizeof(e.nick), "%s", nick.c_str());
    e.untilUnix = until;
    return e;
}

// Run `line` against the fakes as `set` leaves them.
DispatchResult Run(const Registry& reg, const Caller& who, const std::string& line, MuteRec set = MuteRec{}) {
    Rec() = std::move(set);
    return Dispatch(reg, who, line, Seated(), MutePolicy());
}

bool Said(const DispatchResult& r, const std::string& line) {
    return r.ran && r.replies.size() == 1 && r.replies[0] == line;
}

void RegisterCases(Checker& check, const Registry& reg) {
    const CommandSpec* muteRoot = reg.FindRoot("mute", nullptr);
    const CommandSpec* unmuteRoot = reg.FindRoot("unmute", nullptr);
    check(muteRoot != nullptr && unmuteRoot != nullptr && reg.NodeOf(*muteRoot) == "multivoid.mute" &&
              reg.NodeOf(*unmuteRoot) == "multivoid.mute" &&
              reg.FindNode("multivoid.mute.offline") != nullptr && reg.FindNode("multivoid.mute.exempt") != nullptr &&
              reg.FindNode("multivoid.mute.notify") != nullptr && reg.FindNode("multivoid.unmute") == nullptr,
          "mute: /mute and /unmute share the node multivoid.mute and its qualifier nodes");
}

void MuteVerbCases(Checker& check, const Registry& reg, const Caller& console, const Caller& bob) {
    const std::string cy = Repeat("c", 32);
    check(Said(Run(reg, console, "mute Cy 10m spam"), "Muted Cy for 10 min.") && Rec().verb == "mute" &&
              Rec().token.slot == 2 && Rec().token.playerNo == 5 && Rec().token.generation == 9 &&
              Rec().until == kNow + 600 && Rec().reason == "spam",
          "mute: /mute passes the token, the end and the reason");
    check(Rec().told == std::vector<Told>{{3, "Host muted Cy: spam"}} && Rec().logged.size() == 1 &&
              Rec().logged[0].targetId == cy && Rec().logged[0].description == "/mute " + cy + " 1000600 spam",
          "mute: /mute tells the holders and records the end as its epoch second");
    check(Said(Run(reg, console, "mute Cy"), "Muted Cy until someone lifts it.") && Rec().until == 0 &&
              Rec().logged.size() == 1 && Rec().logged[0].description == "/mute " + cy + " forever",
          "mute: /mute with no duration has no end");
    check(Said(Run(reg, console, "mute Cy FOREVER loud"), "Muted Cy until someone lifts it.") && Rec().until == 0 &&
              Rec().reason == "loud",
          "mute: the word forever is no end, and the reason follows it");
    check(Said(Run(reg, console, "mute Cy spamming"), "Muted Cy until someone lifts it.") && Rec().until == 0 &&
              Rec().reason == "spamming",
          "mute: a word that is no duration starts the reason");
    check(Said(Run(reg, console, "mute Cy 2h"), "Muted Cy for 2 hours.") &&
              Said(Run(reg, console, "mute Cy 7d"), "Muted Cy for 7 days."),
          "mute: a length is worded as the player's notice words it");
    {
        MuteRec set;
        set.persisted = false;
        check(Said(Run(reg, console, "mute Cy 10m", set),
                   "Muted Cy for 10 min (for this session only: the mute file cannot be written)."),
              "mute: an unwritable mute file is said in the reply");
    }
    check(Said(Run(reg, bob, "mute Bob"), "You cannot mute yourself.") && Rec().calls == 0 &&
              Said(Run(reg, bob, "mute " + Repeat("b", 32) + " 5m"), "You cannot mute yourself.") &&
              Rec().calls == 0,
          "mute: nobody mutes themselves, by whatever word");
    {
        MuteRec set;
        set.result = ModResult::NoId;
        check(Said(Run(reg, console, "mute Cy", set), "Cy's identity is not proved yet.") && Rec().told.empty() &&
                  Rec().logged.empty(),
              "mute: a player with no proved id is not muted");
        set.result = ModResult::Gone;
        check(Said(Run(reg, console, "mute Cy", set), "Cy already left."), "mute: a player who left is said so");
    }
    {
        const DispatchResult r = Run(reg, console, "mute Host");
        check(!r.ran && r.replies.size() == 1 && r.replies[0] == "That is the host -- it cannot be muted." &&
                  Rec().calls == 0,
              "mute: the host cannot be muted");
    }
    const std::string away = Repeat("e", 32);
    check(Said(Run(reg, console, "mute " + away), "Muted eeeeeeee until someone lifts it.") &&
              Rec().verb == "muteOffline" && Rec().id == away && Rec().nick.empty(),
          "mute: an id that is away is muted offline and named by its start");
    {
        MuteRec set;
        set.recordNick = "Eve";
        check(Said(Run(reg, console, "mute " + away + " 30m", set), "Muted Eve for 30 min.") && Rec().nick == "Eve" &&
                  Rec().until == kNow + 1800,
              "mute: an offline player is named by the record's nick");
    }
}

void UnmuteCases(Checker& check, const Registry& reg, const Caller& console, const Caller& bob) {
    const std::string bobId = Repeat("b", 32);
    MuteRec two;
    two.muted = {Record(Repeat("5", 32), "Ann", 0), Record(bobId, "Bob", kNow + 700),
                 Record(Repeat("9", 32), "Old", kNow)};  // ended
    check(Said(Run(reg, console, "unmute", two), "Muted: Ann (55555555, no end), Bob (bbbbbbbb, 12 min left)") &&
              Rec().calls == 0,
          "mute: /unmute lists who is muted and for how much longer, without the ended");
    check(Said(Run(reg, console, "unmute"), "Nobody is muted."), "mute: /unmute of an empty list says so");
    check(Said(Run(reg, console, "unmute bob", two), "Unmuted Bob.") && Rec().verb == "unmute" && Rec().id == bobId &&
              Rec().logged.size() == 1 && Rec().logged[0].description == "/unmute " + bobId,
          "mute: /unmute lifts a seated player's mute by nick and records it");
    check(Said(Run(reg, console, "unmute #2", two), "Unmuted Bob.") && Rec().id == bobId,
          "mute: /unmute takes a player number");
    check(Said(Run(reg, console, "unmute ANN", two), "Unmuted Ann.") && Rec().id == Repeat("5", 32) &&
              Said(Run(reg, console, "unmute 55555555", two), "Unmuted Ann.") && Rec().id == Repeat("5", 32),
          "mute: /unmute takes an away player's nick or the start of the id");
    check(Said(Run(reg, console, "unmute Old", two), "Old is not muted.") &&
              Said(Run(reg, console, "unmute Cy", two), "Cy is not muted.") &&
              Said(Run(reg, console, "unmute #5", two), "Cy is not muted.") && Rec().calls == 0,
          "mute: /unmute of a player who is not muted says so");
    check(Said(Run(reg, console, "unmute nn", two), "Unmuted Ann.") && Rec().id == Repeat("5", 32) &&
              Said(Run(reg, console, "unmute ob", two), "Unmuted Bob.") && Rec().id == bobId &&
              Said(Run(reg, console, "unmute ld", two), "ld is not muted.") && Rec().calls == 0,
          "mute: /unmute takes part of a muted nick, and not of one that ended");
    {
        MuteRec set;
        set.muted = {Record(Repeat("1", 32), "Bo", 0), Record(Repeat("2", 32), "Bobby", 0),
                     Record(Repeat("3", 32), "x44444444", 0), Record(Repeat("4", 32), "Zed", 0)};
        check(Said(Run(reg, console, "unmute Bo", set), "Unmuted Bo.") && Rec().id == Repeat("1", 32) &&
                  Said(Run(reg, console, "unmute 44444444", set), "Unmuted Zed.") && Rec().id == Repeat("4", 32),
              "mute: a whole nick and then the start of an id come before part of a nick");
        check(Said(Run(reg, console, "unmute obb", set), "Unmuted Bobby.") && Rec().id == Repeat("2", 32) &&
                  Said(Run(reg, console, "unmute b", set),
                       "'b' names several muted players, give more of an id: Bo (11111111), Bobby (22222222)") &&
                  Rec().calls == 0,
              "mute: part of a nick that names two lifts neither");
    }
    {
        // Bob is seated and not muted, Bobby is muted: the whole nick of the first lifts nothing of the second.
        MuteRec set;
        set.muted = {Record(Repeat("2", 32), "Bobby", 0)};
        check(Said(Run(reg, console, "unmute Bob", set), "Bob is not muted.") && Rec().calls == 0,
              "mute: the whole nick of a seated player who is not muted lifts nobody else");
    }
    check(Said(Run(reg, bob, "unmute Bob", two), "You cannot unmute yourself.") && Rec().calls == 0,
          "mute: nobody unmutes themselves");
    {
        MuteRec set = two;
        set.persisted = false;
        check(Said(Run(reg, console, "unmute Bob", set),
                   "Unmuted Bob (for this session only: the mute file cannot be written)."),
              "mute: an unwritable mute file is said when a mute is lifted too");
    }
    {
        MuteRec set = two;
        set.result = ModResult::NotMuted;
        check(Said(Run(reg, console, "unmute Bob", set), "Bob is not muted."), "mute: /unmute answers NotMuted");
    }
    {
        MuteRec twins;
        twins.muted = {Record(Repeat("1", 32), "Twin", 0), Record(Repeat("2", 32), "Twin", 0)};
        check(Said(Run(reg, console, "unmute Twin", twins),
                   "'Twin' names several muted players, give more of an id: Twin (11111111), Twin (22222222)") &&
                  Rec().calls == 0,
              "mute: /unmute of two matches names both and lifts neither");
        twins.muted = {Record(Repeat("1", 32), "Bob", 0), Record(bobId, "Robert", 0)};
        check(Said(Run(reg, console, "unmute Bob", twins), "Unmuted Robert.") && Rec().id == bobId,
              "mute: a nick means the seated player, not a record of the same nick");
        twins.muted = {Record(Repeat("1", 32), "Bob", 0)};
        check(Said(Run(reg, console, "unmute Bob", twins),
                   "The Bob playing here is not muted. Muted and away, by id: Bob (11111111)") &&
                  Rec().calls == 0 &&
                  Said(Run(reg, console, "unmute 11111111", twins), "Unmuted Bob.") && Rec().id == Repeat("1", 32),
              "mute: a muted player whose nick somebody seated has now is lifted by id alone");
    }
    {
        // Eight names of 32 two-byte characters: the list is packed by bytes and no name is cut.
        const std::string body = Repeat("\xd1\x8f", 31);
        MuteRec set;
        for (int i = 0; i < 8; ++i)
            set.muted.push_back(Record(Repeat(std::to_string(i).c_str(), 32), body + std::to_string(i), 0));
        const DispatchResult r = Run(reg, console, "unmute", set);
        std::string all;
        bool fits = true;
        for (const std::string& line : r.replies) {
            fits = fits && line.size() <= sizeof(coop::net::CommandReplyPayload::text);
            all += line + "\n";
        }
        bool every = true;
        for (int i = 0; i < 8; ++i) every = every && all.find(body + std::to_string(i) + " (") != std::string::npos;
        check(r.ran && r.replies.size() > 1 && fits && every && r.replies[0].rfind("Muted: ", 0) == 0,
              "mute: a long list is split into replies a line carries, with every name");
    }
    {
        MuteRec set;
        set.hosted = false;
        check(Said(Run(reg, console, "mute Cy", set), "There is no hosted session.") &&
                  Said(Run(reg, console, "unmute", set), "There is no hosted session.") && Rec().calls == 0,
              "mute: both roots answer first that there is no hosted session");
    }
}

// A Duration that was not given allowForever takes no `forever`.
void ForeverCases(Checker& check, const Caller& console) {
    Registry reg;
    CommandSpec c;
    c.name = "timed";
    c.description = "A command with a duration.";
    c.args = {{"for", ArgKind::Duration, false}};
    c.handler = [](Context& ctx) { ctx.Reply("ran"); };
    const bool registered = reg.Register(std::move(c), nullptr);
    const DispatchResult r = Dispatch(reg, console, "timed forever", Seated(), MutePolicy());
    check(registered && !r.ran && r.replies.size() == 1 &&
              r.replies[0] == "'forever' is not a duration (like 30m, 2h or 1d12h). Usage: /timed <for>",
          "mute: a duration that does not allow forever refuses the word");
}

std::string Offered(const CompletionCatalog& cat, std::string_view line, const std::vector<PlayerHint>& players) {
    std::string out;
    for (const CompletionCandidate& c : CompleteCommandLine(cat, line, players).candidates)
        out += "[" + c.insertText + "]";
    return out;
}

void CompletionCases(Checker& check, const Registry& reg) {
    const auto catalog = BuildCompletionCatalog(reg);
    const std::vector<PlayerHint> players = {{"Alice", 2},
                                             {"Bob", 3, true},
                                             {"Ann", 0, true, true, "5e6f7a8b"},
                                             {"", 0, true, true, "9a9a9a9a"}};
    check(Offered(*catalog, "unmute ", players) == "[9a9a9a9a][Ann][Bob]",
          "mute: /unmute completes the muted alone, those who are away too");
    const std::string seatedOnly = "[Alice][Bob][@s][@p][@a][@r]";
    check(Offered(*catalog, "mute ", players) == seatedOnly && Offered(*catalog, "kick ", players) == seatedOnly,
          "mute: no other argument completes a player who is away");
    check(Offered(*catalog, "unmute #", players) == "[#3]", "mute: /unmute completes a muted player's number");
    check(CompleteCommandLine(*catalog, "unmute ", players).mutedWord &&
              !CompleteCommandLine(*catalog, "mute ", players).mutedWord &&
              !CompleteCommandLine(*catalog, "unm", players).mutedWord,
          "mute: completion says when the word is a muted one");
    check(Offered(*catalog, "mute Bob ", players) == "[5m][30m][1h][1d][forever]",
          "mute: /mute completes the durations and forever");
}

}  // namespace

void MuteCases(Checker& check) {
    const Caller console{0, 0, true};
    Caller bob;
    bob.slot = 1;
    bob.generation = 7;
    bob.playerId = Repeat("b", 32);

    Registry reg;
    check(moderation::Register(reg, moderation::Ports{}) && mute::Register(reg, FakePorts()),
          "mute: the mute roots register beside the moderation ones");
    RegisterCases(check, reg);
    MuteVerbCases(check, reg, console, bob);
    UnmuteCases(check, reg, console, bob);
    ForeverCases(check, console);
    CompletionCases(check, reg);
    Rec() = MuteRec{};
}

}  // namespace coop::commands

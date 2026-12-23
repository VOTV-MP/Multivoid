// coop/commands/commands_cases_makers.cpp -- who makes a mute or a ban: the maker each command hands its verb
// ("" for the console, the guest's proved id else), the refusal of a guest with no proved id, and the reply for a
// record the host made. The rule itself is the two stores' (coop/moderation/record_maker), pinned by their own
// selftests. Fake ports that record into statics local to this file. Called from RunSelftest.

#include "coop/commands/command_dispatcher.h"
#include "coop/commands/command_registry.h"
#include "coop/commands/commands_selftest.h"
#include "coop/commands/moderation_commands.h"
#include "coop/commands/mute_commands.h"

#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace coop::commands {
namespace {

using coop::moderation::ModResult;
using coop::moderation::PlayerToken;

const char* const kRefused = "The host did this: only the host can change it.";
const char* const kUnproved = "Your identity is not proved yet.";

struct Got {
    ModResult result = ModResult::Done;
    int calls = 0;
    std::string by = "unset";
};

Got& G() {
    static Got got;
    return got;
}

ModResult Take(const char* by) {
    ++G().calls;
    G().by = by;
    return G().result;
}

std::string Id(char c) { return std::string(32, c); }

std::vector<coop::mute_list::Entry> Muted() {
    coop::mute_list::Entry e;
    std::snprintf(e.id, sizeof(e.id), "%s", Id('c').c_str());
    std::snprintf(e.nick, sizeof(e.nick), "%s", "Cy");
    return {e};
}

moderation::Ports ModerationPorts() {
    moderation::Ports p;
    p.kick = [](const PlayerToken&, const char*, const char* by) { return Take(by); };
    p.ban = [](const PlayerToken&, const char*, bool, const char* by) { return Take(by); };
    p.banOffline = [](const char*, const char*, bool, const char* by) { return Take(by); };
    p.unban = [](const char*, const char* by) { return Take(by); };
    p.hosted = [] { return true; };
    p.idsWithPrefix = [](std::string_view) { return std::vector<std::string>{Id('e')}; };
    p.recordNick = [](std::string_view) { return std::string("Eve"); };
    p.notify = [](const Caller&, std::string_view) {};
    return p;
}

mute::Ports MutePorts() {
    mute::Ports p;
    p.mute = [](const PlayerToken&, long long, const char*, const char* by) { return Take(by); };
    p.muteOffline = [](const char*, const char*, long long, const char*, const char* by) { return Take(by); };
    p.unmute = [](const char*, const char* by) { return Take(by); };
    p.muted = &Muted;
    p.persisted = [] { return true; };
    p.now = [] { return 1000000LL; };
    p.hosted = [] { return true; };
    p.recordNick = [](std::string_view) { return std::string("Eve"); };
    p.notify = [](const Caller&, std::string_view) {};
    return p;
}

std::vector<PlayerView> Seated() {
    std::vector<PlayerView> out;
    const char* const nicks[] = {"Host", "Bob", "Cy"};
    for (int slot = 0; slot < 3; ++slot) {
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

Policy MakersPolicy() {
    Policy p;
    p.check = [](const Caller&, std::string_view, bool) { return true; };
    p.isExplicit = [](std::string_view, std::string_view) { return false; };
    p.guarded = [](std::string_view) { return false; };
    p.known = [](std::string_view) { return true; };
    p.nowSeconds = [] { return 1000000LL; };
    return p;
}

DispatchResult Run(const Registry& reg, const Caller& who, const std::string& line,
                   ModResult result = ModResult::Done) {
    G() = Got{};
    G().result = result;
    return Dispatch(reg, who, line, Seated(), MakersPolicy());
}

bool Replied(const DispatchResult& r, const char* line) {
    return r.replies.size() == 1 && r.replies[0] == line;
}

}  // namespace

void MakerCases(Checker& check) {
    Registry reg;
    check(moderation::Register(reg, ModerationPorts()) && mute::Register(reg, MutePorts()),
          "makers: the moderation and mute roots register");
    const Caller console{0, 0, true};
    Caller bob{1, 5, false};
    bob.playerId = Id('b');
    Caller nobody = bob;
    nobody.playerId.clear();

    // Every verb that writes or lifts a record.
    const std::string eve = Id('e');
    const std::string lines[] = {"ban Cy", "banid Cy", "ban " + eve, "unban eeeeeeee",
                                 "mute Cy", "mute " + eve, "unmute Cy"};
    for (const std::string& line : lines) {
        Run(reg, console, line);
        check(G().calls == 1 && G().by.empty(), "makers: the console's act keeps no maker");
        Run(reg, bob, line);
        check(G().calls == 1 && G().by == Id('b'), "makers: a guest's act keeps the guest's proved id");
        check(Replied(Run(reg, nobody, line), kUnproved) && G().calls == 0,
              "makers: a guest with no proved id writes nothing");
        check(Replied(Run(reg, bob, line, ModResult::HostsRecord), kRefused),
              "makers: a record the host made is refused with its line");
    }
    // A kick writes no record, and hands its maker on for the close's text.
    Run(reg, console, "kick Cy");
    check(G().calls == 1 && G().by.empty(), "makers: the console's kick names no maker");
    Run(reg, bob, "kick Cy");
    check(G().calls == 1 && G().by == Id('b'), "makers: a guest's kick hands on the guest's proved id");
    using coop::moderation::CloseText;
    check(CloseText("", "griefing", "kicked by host") == "griefing" &&
              CloseText("", "", "kicked by host") == "kicked by host" &&
              CloseText("Ghezra", "griefing", "kicked by host") == "Ghezra\x1f" "griefing" &&
              CloseText("Ghezra", "", "kicked by host") == "Ghezra\x1f" &&
              CloseText("Ghe\x1f" "zra", "grief\x1f" "ing", "kicked by host") == "Ghezra\x1f" "griefing",
          "makers: a guest's close holds their name and reason apart, the host's keeps the reason or the default");
    const auto reads = [](std::string_view text, std::string_view maker, std::string_view reason) {
        const coop::moderation::CloseParts parts = coop::moderation::ReadCloseText(text);
        return parts.maker == maker && parts.reason == reason;
    };
    check(reads("Ghezra\x1f" "griefing", "Ghezra", "griefing") && reads("Ghezra\x1f", "Ghezra", "") &&
              reads("Anna: griefing\x1f", "Anna: griefing", ""),
          "makers: the reader takes a guest's close apart");
    check(reads("griefing", "", "griefing") && reads("\x1f" "griefing", "", "griefing") &&
              reads("a\x1f" "b\x1f" "c", "", "abc") && reads("\x1f", "", ""),
          "makers: a stray or doubled separator, or an empty name, is plain text and no maker");
    G() = Got{};
}

}  // namespace coop::commands

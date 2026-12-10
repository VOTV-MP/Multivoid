// coop/commands/commands_cases_complete.cpp -- the cases of the chat bar's command completion
// (command_complete.h): CompleteCommandLine over a catalog built from a test tree and the real
// server settings, each case a fixed line and the suggestions it must give. Called from
// RunSelftest.

#include "coop/commands/command_args.h"
#include "coop/commands/command_complete.h"
#include "coop/commands/command_dispatcher.h"
#include "coop/commands/command_registry.h"
#include "coop/commands/commands_selftest.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace coop::commands {
namespace {

void Noop(Context&) {}

CommandSpec Leaf(const char* name, const char* description, std::vector<ArgSpec> args) {
    CommandSpec c;
    c.name = name;
    c.description = description;
    c.args = std::move(args);
    c.handler = &Noop;
    return c;
}

// help, kick <who> [reason...], tp <who...>, set <setting> <value...>, a console-only home, and
// time [set|add] with the alias `day`.
bool BuildTree(Registry& reg) {
    bool ok = RegisterBuiltins(reg);
    ok = reg.Register(Leaf("kick", "Removes a player from the session.",
                           {{"who", ArgKind::Player, false}, {"reason", ArgKind::Rest, true}}),
                      nullptr) && ok;
    ok = reg.Register(Leaf("tp", "Teleports players.", {{"who", ArgKind::Players, false}}), nullptr) && ok;
    ok = reg.Register(Leaf("set", "Changes a server setting.",
                           {{"setting", ArgKind::Word, false}, {"value", ArgKind::Rest, false}}),
                      nullptr) && ok;
    CommandSpec home = Leaf("home", "Goes home.", {});
    home.consoleOnly = true;
    ok = reg.Register(std::move(home), nullptr) && ok;
    CommandSpec time = Leaf("time", "Shows the time of day.", {});
    time.subVerbs = {Leaf("set", "Sets the time of day.", {{"value", ArgKind::Word, false}}),
                     Leaf("add", "Moves the time of day on.", {{"amount", ArgKind::Word, false}})};
    time.aliases = {{"day", "set day"}};
    ok = reg.Register(std::move(time), nullptr) && ok;
    return ok;
}

const CompletionCandidate* Find(const CompletionResult& r, std::string_view insertText) {
    for (const CompletionCandidate& c : r.candidates)
        if (c.insertText == insertText) return &c;
    return nullptr;
}

bool StartsWith(std::string_view s, std::string_view prefix) { return s.substr(0, prefix.size()) == prefix; }

}  // namespace

void CompleteCases(Checker& check, bool breakIt) {
    Registry reg;
    check(BuildTree(reg), "complete: the test tree registers");
    const auto catalog = BuildCompletionCatalog(reg);
    const std::vector<PlayerHint> players = {{"Alice", 2}, {"Bob", 3}, {"Mad Max", 4}};
    const auto run = [&](std::string_view line, bool op) {
        return CompleteCommandLine(*catalog, line, op, players);
    };

    // The first word: every root and alias, in name order; a console-only root only for the console.
    {
        const CompletionResult all = run("", false);
        check(Find(all, "kick") && Find(all, "time") && Find(all, "day") && Find(all, "help"),
              "complete: an empty line lists the roots and the alias");
        check(Find(all, "home") == nullptr, "complete: a console-only root is hidden from a client");
        check(Find(run("", true), "home") != nullptr, "complete: the console sees the console-only root");
        // A bare slash, or a slash and spaces, is a defined answer: every root, replacing nothing.
        check(all.replaceFrom == 0 && all.replaceLen == 0 && all.usageLine.empty(),
              "complete: an empty command line replaces nothing");
        const CompletionResult blank = run("  ", false);
        check(blank.replaceFrom == 2 && blank.replaceLen == 0 && Find(blank, "help") != nullptr,
              "complete: a line of spaces suggests the roots after them");
    }
    {
        const CompletionResult r = run("ki", false);
        check(r.candidates.size() == 1 && r.candidates[0].insertText == "kick" &&
                  r.candidates[0].appendSpace && r.replaceFrom == 0 && r.replaceLen == 2,
              "complete: 'ki' completes to kick over the two typed bytes");
        check(r.usageLine.empty(), "complete: a partial root has no usage line yet");
    }
    {
        // A prefix that names one root asks for a space (Tab inserts it and moves on); the drill types it.
        const CompletionResult r = run("hel", false);
        check(r.candidates.size() == 1 && r.candidates[0].insertText == "help" && r.candidates[0].appendSpace,
              "complete: 'hel' completes to help with its space");
    }
    {
        const CompletionResult r = run("kick", false);
        check(StartsWith(r.usageLine, "/kick <who>") && r.usageDesc == "Removes a player from the session.",
              "complete: a whole root shows its usage and description");
    }
    {
        // The red's wrong expectation: 'zzz' names nothing, so it must give none.
        const CompletionResult r = run("zzz", false);
        check(r.candidates.empty() == !breakIt && r.usageLine.empty(), "complete: an unknown root gives nothing");
    }

    // Player targets.
    {
        const CompletionResult r = run("kick ", false);
        check(r.replaceFrom == 5 && r.replaceLen == 0 && Find(r, "Alice") && Find(r, "Bob") &&
                  Find(r, "@a") && Find(r, "@s"),
              "complete: a player argument lists the players and the selectors");
        const CompletionCandidate* bob = Find(r, "Bob");
        check(bob && bob->hint == "#3" && bob->appendSpace, "complete: a player candidate carries its number");
        const CompletionCandidate* max = Find(r, "\"Mad Max\"");
        check(max && max->displayText == "Mad Max", "complete: a nick with a space is quoted on insert");
    }
    {
        const CompletionResult r = run("kick bo", false);
        check(r.candidates.size() == 1 && r.candidates[0].insertText == "Bob" && r.replaceFrom == 5 &&
                  r.replaceLen == 2,
              "complete: a nick prefix narrows to one player, case-folded");
        const CompletionResult h = run("kick #2", false);
        check(h.candidates.size() == 1 && h.candidates[0].insertText == "#2" && h.candidates[0].hint == "Alice",
              "complete: '#2' finds the player by number");
        const CompletionResult after = run("kick Bob ", false);
        check(after.candidates.empty() && StartsWith(after.usageLine, "/kick <who> [reason"),
              "complete: the reason is free text, so nothing is suggested after the target");
    }

    // Sub-verbs and aliases.
    {
        const CompletionResult r = run("time ", false);
        check(r.candidates.size() == 2 && Find(r, "add") && Find(r, "set"),
              "complete: a parent lists its sub-verbs");
        const CompletionResult s = run("time s", false);
        check(s.candidates.size() == 1 && s.candidates[0].insertText == "set" && s.candidates[0].appendSpace,
              "complete: a sub-verb prefix narrows, and a verb with an argument asks for a space");
        const CompletionResult a = run("da", false);
        const CompletionCandidate* day = Find(a, "day");
        check(day && day->hint == "-> /time set day", "complete: an alias names the line it stands for");
    }

    // Settings, from the real server rows.
    {
        const CompletionResult r = run("set ", true);
        check(!catalog->settings.empty() && r.candidates.size() == catalog->settings.size(),
              "complete: /set lists every server setting");
        const SettingHint* flag = nullptr;
        for (const SettingHint& s : catalog->settings)
            if (s.valueChoices.size() == 2 && s.valueChoices[0] == "true") { flag = &s; break; }
        check(flag != nullptr, "complete: a server flag setting exists to test its values");
        if (flag != nullptr) {
            const CompletionResult v = run("set " + flag->key + " ", true);
            check(v.candidates.size() == 2 && Find(v, "true") && Find(v, "false"),
                  "complete: a flag setting offers true and false");
        }
    }
}

}  // namespace coop::commands

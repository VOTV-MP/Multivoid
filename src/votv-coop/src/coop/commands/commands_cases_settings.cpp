// coop/commands/commands_cases_settings.cpp -- the cases of coop/commands/settings_commands.h:
// each verb's replies and the arguments its setter receives, over fake ports that record into
// statics local to this file. Called from RunSelftest.

#include "coop/commands/command_budget.h"
#include "coop/commands/command_dispatcher.h"
#include "coop/commands/command_registry.h"
#include "coop/commands/command_targets.h"
#include "coop/commands/commands_selftest.h"
#include "coop/commands/settings_commands.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/permissions/action_log.h"
#include "coop/permissions/explicit_only.h"

#include <string>
#include <string_view>
#include <vector>

namespace coop::commands {
namespace {

using config::SetResult;
using Ports = settings::Ports;
namespace reg_ns = coop::config_registry;

// What one set of fake ports received and what it answers.
struct Rec {
    SetResult result = SetResult::Saved;
    bool validOk = true;
    std::string why;
    // The text the row reads before the verb ran and after it; `changed` flips when a setter runs.
    std::string before, after;
    bool changed = false;
    // The row the fake finds for the typed key when set, else the voice range.
    const reg_ns::Row* found = nullptr;
    std::vector<coop::permissions::Action> logged;
    int sets = 0;
    int resets = 0;
    int sessionSets = 0;
    int sessionResets = 0;
    // The text the host's own install gives the row, as the fake answers it.
    std::string own;
    std::string setKey;
    std::string setValue;
    std::string resetKey;
    std::string validValue;
    int by = -1;  // the slot a session setter was given
};

// Two sets of ports with separate records: `Id` is only a name for the statics. The server row is
// the real voice range; the local row the real display name, which the fake never finds.
template <int Id>
struct Fakes {
    static Rec& R() {
        static Rec rec;
        return rec;
    }
    static const char* CredentialKey(std::string_view key) {
        return key == "net.lobby_password" ? "net.lobby_password" : nullptr;
    }
    static const reg_ns::Row* FindServerRow(std::string_view key) {
        if (R().found != nullptr) return R().found;
        return key == "voice.distance_cm" ? reg_ns::rows::voice_distance_cm.row : nullptr;
    }
    static bool Valid(const reg_ns::Row*, const std::string& value, std::string* why) {
        R().validValue = value;
        if (!R().validOk && why) *why = R().why;
        return R().validOk;
    }
    static SetResult Set(const reg_ns::Row* row, const char* value) {
        R().sets++;
        R().setKey = row->key;
        R().setValue = value;
        R().changed = true;
        return R().result;
    }
    static SetResult Reset(const reg_ns::Row* row) {
        R().resets++;
        R().resetKey = row->key;
        R().changed = true;
        return R().result;
    }
    static SetResult SetForSession(const reg_ns::Row* row, const char* value, uint8_t by) {
        R().by = by;
        R().sessionSets++;
        R().setKey = row->key;
        R().setValue = value;
        R().changed = true;
        return SetResult::HeldNotSaved;
    }
    static SetResult ResetForSession(const reg_ns::Row* row, uint8_t by) {
        R().by = by;
        R().sessionResets++;
        R().resetKey = row->key;
        R().changed = true;
        return SetResult::HeldNotSaved;
    }
    static std::string Current(const reg_ns::Row*) { return R().changed ? R().after : R().before; }
    static std::string Own(const reg_ns::Row*) { return R().own; }
    static void Log(const coop::permissions::Action& a) { R().logged.push_back(a); }
    static Ports MakePorts() {
        Ports p;
        p.credentialKey = &CredentialKey;
        p.findServerRow = &FindServerRow;
        p.valid = &Valid;
        p.set = &Set;
        p.reset = &Reset;
        p.setForSession = &SetForSession;
        p.resetForSession = &ResetForSession;
        p.own = &Own;
        p.current = &Current;
        p.log = &Log;
        return p;
    }
};

bool AllowAll(const Caller&, std::string_view, bool) { return true; }
bool DenyAll(const Caller&, std::string_view, bool) { return false; }

Policy PolicyWith(CheckFn check) {
    Policy p;
    p.check = check;
    return p;
}

bool Said(const DispatchResult& r, const char* line) {
    return r.ran && r.replies.size() == 1 && r.replies[0] == line;
}

// Run `line` with the fake answering `result`, the value it reads back after a setter ran being
// `after` and the value it read before that being `before`.
template <int Id>
DispatchResult RunAs(const Registry& reg, const char* line, SetResult result, const char* after = "",
                     const char* before = "", const Caller& caller = Caller{0, 0, true},
                     const reg_ns::Row* found = nullptr, const char* own = "") {
    Fakes<Id>::R() = Rec{};
    Fakes<Id>::R().result = result;
    Fakes<Id>::R().after = after;
    Fakes<Id>::R().before = before;
    Fakes<Id>::R().found = found;
    Fakes<Id>::R().own = own;
    return Dispatch(reg, caller, line, {}, PolicyWith(&AllowAll));
}

// One record, every field: who acted, the setting (its key and its label or key), the command line.
bool OneSetting(const std::vector<coop::permissions::Action>& logged, const std::string& sourceId,
                const char* targetId, const char* targetName, const std::string& description) {
    if (logged.size() != 1) return false;
    const coop::permissions::Action& a = logged[0];
    return a.sourceId == sourceId && a.sourceName == "Someone" && a.targetType == "setting" &&
           a.targetId == targetId && a.targetName == targetName && a.description == description;
}

// The records /set leaves: one per change of the row's text, none otherwise. `breakIt` is the red
// arm: the first acting case then expects no record, so its check must fail.
void SetLogCases(Checker& check, const Registry& reg, bool breakIt) {
    using F = Fakes<1>;
    RunAs<1>(reg, "set voice.distance_cm 6000", SetResult::Saved, "6000", "4800");
    check(breakIt ? F::R().logged.empty()
                  : OneSetting(F::R().logged, "", "voice.distance_cm", "Voice range", "/set voice.distance_cm 6000"),
          "settings action log: /set records the setting, its label and the value it now holds");
    RunAs<1>(reg, "set voice.distance_cm 6000", SetResult::Saved, "6000", "6000");
    check(F::R().sets == 1 && F::R().logged.empty(),
          "settings action log: /set that leaves the text as it was records nothing");
    RunAs<1>(reg, "set voice.distance_cm 6000", SetResult::HeldNotSaved, "6000", "4800");
    check(OneSetting(F::R().logged, "", "voice.distance_cm", "Voice range", "/set voice.distance_cm 6000"),
          "settings action log: /set held and not saved still records the change");
    RunAs<1>(reg, "set voice.distance_cm 6000", SetResult::Refused, "6000", "4800");
    check(F::R().sets == 1 && F::R().logged.empty(),
          "settings action log: /set the setter refused records nothing");
    {
        Fakes<1>::R() = Rec{};
        F::R().validOk = false;
        F::R().why = "not a number in [0, 1e+06]";
        Dispatch(reg, Caller{0, 0, true}, "set voice.distance_cm banana", {}, PolicyWith(&AllowAll));
        check(F::R().sets == 0 && F::R().logged.empty(),
              "settings action log: /set of a value the reader refuses records nothing");
    }
    RunAs<1>(reg, "set nosuch.key 1", SetResult::Saved, "1", "0");
    check(F::R().sets == 0 && F::R().logged.empty(),
          "settings action log: /set of an unknown key records nothing");
    {
        Caller c;
        c.slot = 0;
        c.isOperator = true;
        c.playerId = std::string(32, 'c');
        RunAs<1>(reg, "set voice.distance_cm 6000", SetResult::Saved, "6000", "4800", c);
        check(OneSetting(F::R().logged, std::string(32, 'c'), "voice.distance_cm", "Voice range",
                         "/set voice.distance_cm 6000"),
              "settings action log: the record's source id is the caller's proved id");
    }
    RunAs<1>(reg, "set net.nick Bob", SetResult::Saved, "Bob", "Pat", Caller{0, 0, true},
             reg_ns::rows::net_nick.row);
    check(OneSetting(F::R().logged, "", "net.nick", "net.nick", "/set net.nick Bob"),
          "settings action log: a row with no label is recorded under its key");
}

void SetCases(Checker& check, const Registry& reg, bool breakActionLog) {
    using F = Fakes<1>;
    check(Said(RunAs<1>(reg, "set voice.distance_cm 6000", SetResult::Saved, "6000"),
               "voice.distance_cm is now 6000.") &&
              F::R().sets == 1 && F::R().resets == 0 && F::R().setKey == "voice.distance_cm" &&
              F::R().setValue == "6000" && F::R().validValue == "6000",
          "settings: /set validates the typed value, sets the row and says what it resolves to now");
    check(Said(RunAs<1>(reg, "set voice.distance_cm 6000", SetResult::HeldNotSaved, "6000"),
               "voice.distance_cm is now 6000 for this game; the settings file could not be written."),
          "settings: /set answers a set that was held and not saved");
    check(Said(RunAs<1>(reg, "set voice.distance_cm 6000", SetResult::Refused),
               "voice.distance_cm was not changed.") &&
              F::R().sets == 1,
          "settings: /set answers a set the setter refused");
    check(Said(RunAs<1>(reg, "set net.description two words", SetResult::Saved, "two words", "", Caller{0, 0, true},
                        reg_ns::rows::net_description.row),
               "net.description is now two words.") &&
              F::R().setValue == "two words",
          "settings: /set passes the raw remainder of the line as a string row's value");
    {
        Fakes<1>::R() = Rec{};
        F::R().validOk = false;
        F::R().why = "not a number in [0, 1e+06]";
        const DispatchResult r =
            Dispatch(reg, Caller{0, 0, true}, "set voice.distance_cm banana", {}, PolicyWith(&AllowAll));
        check(Said(r, "voice.distance_cm: not a number in [0, 1e+06]") && F::R().sets == 0 &&
                  F::R().validValue == "banana",
              "settings: /set refuses a value the reader refuses, with its reason, and sets nothing");
    }
    check(Said(RunAs<1>(reg, "set nosuch.key 1", SetResult::Saved), "No server setting is named nosuch.key.") &&
              F::R().sets == 0,
          "settings: /set of an unknown key says so and sets nothing");
    SetLogCases(check, reg, breakActionLog);
}

void ResetCases(Checker& check, const Registry& reg) {
    using F = Fakes<1>;
    check(Said(RunAs<1>(reg, "reset voice.distance_cm", SetResult::Saved, "4800"),
               "voice.distance_cm is back to 4800.") &&
              F::R().resets == 1 && F::R().sets == 0 && F::R().resetKey == "voice.distance_cm",
          "settings: /reset resets the row and says what it resolves to now");
    check(Said(RunAs<1>(reg, "reset voice.distance_cm", SetResult::HeldNotSaved, "6000"),
               "voice.distance_cm could not be reset: the settings file could not be written, so its "
               "stored value still answers."),
          "settings: /reset answers a reset that was held and not saved");
    check(Said(RunAs<1>(reg, "reset voice.distance_cm", SetResult::Refused),
               "voice.distance_cm was not changed."),
          "settings: /reset answers a reset the setter refused");
    check(Said(RunAs<1>(reg, "reset nosuch.key", SetResult::Saved), "No server setting is named nosuch.key.") &&
              F::R().resets == 0,
          "settings: /reset of an unknown key says so and resets nothing");
    RunAs<1>(reg, "reset voice.distance_cm", SetResult::Saved, "4800", "6000");
    check(OneSetting(F::R().logged, "", "voice.distance_cm", "Voice range", "/reset voice.distance_cm"),
          "settings action log: /reset records the setting and the command line");
    RunAs<1>(reg, "reset voice.distance_cm", SetResult::Saved, "4800", "4800");
    check(F::R().resets == 1 && F::R().logged.empty(),
          "settings action log: /reset that leaves the text as it was records nothing");
    RunAs<1>(reg, "reset voice.distance_cm", SetResult::HeldNotSaved, "4800", "6000");
    check(OneSetting(F::R().logged, "", "voice.distance_cm", "Voice range", "/reset voice.distance_cm"),
          "settings action log: /reset held and not saved records the change it made");
    RunAs<1>(reg, "reset voice.distance_cm", SetResult::Refused, "4800", "6000");
    check(F::R().resets == 1 && F::R().logged.empty(),
          "settings action log: /reset the setter refused records nothing");
    RunAs<1>(reg, "reset nosuch.key", SetResult::Saved, "1", "0");
    check(F::R().resets == 0 && F::R().logged.empty(),
          "settings action log: /reset of an unknown key records nothing");
}

void RefusalCases(Checker& check, const Registry& reg) {
    using F = Fakes<1>;
    check(Said(RunAs<1>(reg, "set net.nick Bob", SetResult::Saved), "No server setting is named net.nick.") &&
              F::R().sets == 0,
          "settings: /set of a local row is refused, the ports finding no server row for it");
    check(Said(RunAs<1>(reg, "reset net.nick", SetResult::Saved), "No server setting is named net.nick.") &&
              F::R().resets == 0,
          "settings: /reset of a local row is refused, the ports finding no server row for it");
    {
        const DispatchResult r = RunAs<1>(reg, "set net.lobby_password hunter2", SetResult::Saved);
        check(Said(r, "net.lobby_password holds a credential; it is not set by a command.") &&
                  F::R().sets == 0 && F::R().validValue.empty() &&
                  r.replies[0].find("hunter2") == std::string::npos,
              "settings: /set of a credential row answers with its own reply and never echoes the value");
    }
    check(Said(RunAs<1>(reg, "reset net.lobby_password", SetResult::Saved),
               "net.lobby_password holds a credential; it is not set by a command.") &&
              F::R().resets == 0,
          "settings: /reset of a credential row answers with its own reply");
    RunAs<1>(reg, "set net.lobby_password hunter2", SetResult::Saved, "x", "y");
    check(F::R().logged.empty(), "settings action log: /set of a credential row records nothing");
    RunAs<1>(reg, "reset net.lobby_password", SetResult::Saved, "x", "y");
    check(F::R().logged.empty(), "settings action log: /reset of a credential row records nothing");
}

// A value the row reads as something other than its default, so a set of it is a change.
std::string OtherValue(const reg_ns::Row* row) {
    switch (row->kind) {
        case reg_ns::Kind::Flag: return row->defB ? "0" : "1";
        case reg_ns::Kind::Int: {
            const long lo = static_cast<long>(row->lo);
            return std::to_string(row->defI == lo ? lo + 1 : lo);
        }
        case reg_ns::Kind::Float: return std::to_string(row->defF + 1.0f);
        case reg_ns::Kind::Enum: {
            const std::string tokens = row->tokens;
            const std::string first = tokens.substr(0, tokens.find('|'));
            if (!row->defS || first != row->defS) return first;
            const size_t from = first.size() + 1;
            return tokens.substr(from, tokens.find('|', from) - from);
        }
        default: {
            // A row made of declared words takes no other text.
            const reg_ns::RowWords* const words = reg_ns::WordsOf(row);
            if (!words) return "x";
            const std::string list = words->list;
            const std::string first = list.substr(0, list.find('|'));
            return row->defS && first == row->defS ? std::string(words->alone) : first;
        }
    }
}

// Who changes what, over the real table: a guest holding both rights changes every row declared Server, and nothing else,
// through the session's setters alone; the operator changes every server row through the file's. The two cheat rows are
// named here, not read from their flag.
void CallerRowCases(Checker& check, const Registry& reg) {
    using F = Fakes<1>;
    const Caller guest{1, 7, false};
    const Caller host{0, 0, true};
    size_t count = 0;
    const reg_ns::Row* rows = reg_ns::Rows(count);
    int rules = 0, hosts = 0, cheats = 0;
    bool rulesPass = true, hostsRefused = true, cheatsPass = true, operatorPasses = true;
    for (size_t i = 0; i < count; ++i) {
        const reg_ns::Row* row = &rows[i];
        // A result row is no setting: no port finds it.
        if (!reg_ns::IsServerScope(row) || reg_ns::IsCredentialKey(row->key) || reg_ns::IsResultRow(row)) continue;
        reg_ns::RowScope scope = reg_ns::RowScope::Dev;
        reg_ns::ScopeOf(row, scope);
        const bool cheat = row == reg_ns::rows::net_cheats.row || row == reg_ns::rows::net_allow_player_cheats.row;
        const bool open = scope == reg_ns::RowScope::Server;
        const std::string key = row->key;
        const std::string refusal = "Only the host can change " + key + ".";
        bool ran = true, refused = true;
        const std::string value = OtherValue(row);
        // A set finds the default in force; a reset finds `value` in force over a file that gives the default.
        for (const bool reset : {false, true}) {
            const std::string line = reset ? "reset " + key : "set " + key + " " + value;
            const char* after = reset ? "" : value.c_str();
            const char* before = reset ? value.c_str() : "";
            const DispatchResult g = RunAs<1>(reg, line.c_str(), SetResult::Saved, after, before, guest, row);
            const int file = F::R().sets + F::R().resets;
            const int session = F::R().sessionSets + F::R().sessionResets;
            ran = ran && session == 1 && file == 0;
            refused = refused && session == 0 && file == 0 && F::R().logged.empty() && Said(g, refusal.c_str());
            RunAs<1>(reg, line.c_str(), SetResult::Saved, after, before, host, row);
            operatorPasses = operatorPasses && F::R().sets + F::R().resets == 1 &&
                             F::R().sessionSets + F::R().sessionResets == 0;
        }
        if (cheat) {
            ++cheats;
            cheatsPass = cheatsPass && ran && open;
        } else if (open) {
            ++rules;
            rulesPass = rulesPass && ran;
        } else {
            ++hosts;
            hostsRefused = hostsRefused && refused;
        }
    }
    check(rules > 0 && rulesPass, "settings: a guest holding both rights sets and resets every co-op rule");
    check(hosts > 0 && hostsRefused, "settings: a guest holding both rights changes no host setting, by /set or /reset");
    check(cheats == 2 && cheatsPass, "settings: a guest holding both rights sets and resets both cheat rows");
    check(!reg_ns::rows::net_cheats.row->defB, "settings: net.cheats is off by default");
    check(operatorPasses, "settings: the operator sets and resets every server row");
}

// The nodes the guest of RightCases holds.
bool g_holdsSet = false, g_holdsSwitch = false;
bool HeldCheck(const Caller& caller, std::string_view node, bool declared) {
    if (caller.isOperator) return true;
    if (node == "multivoid.set") return g_holdsSet;
    if (node == coop::permissions::kCheatsSwitchNode) return g_holdsSwitch;
    return declared;
}

// Each of the two rights against a rule, a cheat row and a host's own setting, and what /help lists for it.
void RightCases(Checker& check, const Registry& reg) {
    using F = Fakes<1>;
    const Caller guest{1, 7, false};
    const std::string rules = NotGiven("change the co-op rules"), cheats = NotGiven("turn cheats on and off");
    const std::string hosts = "Only the host can change net.description.";
    struct Line {
        const reg_ns::Row* row;
        const char* line;
    };
    const Line lines[] = {{reg_ns::rows::voice_distance_cm.row, "set voice.distance_cm 6000"},
                          {reg_ns::rows::net_cheats.row, "set net.cheats 1"},
                          {reg_ns::rows::net_description.row, "set net.description theirs"}};
    bool table = true, help = true;
    for (const bool set : {false, true}) {
        for (const bool sw : {false, true}) {
            g_holdsSet = set;
            g_holdsSwitch = sw;
            for (const Line& l : lines) {
                F::R() = Rec{};
                F::R().found = l.row;
                const DispatchResult r = Dispatch(reg, guest, l.line, {}, PolicyWith(&HeldCheck));
                const int session = F::R().sessionSets;
                if (!set && !sw) table = table && !r.ran && session == 0 && r.replies == std::vector<std::string>{rules};
                else if (l.row == lines[2].row) table = table && session == 0 && Said(r, hosts.c_str());
                else if (l.row == lines[0].row) table = table && (set ? session == 1 : session == 0 && Said(r, rules.c_str()));
                else table = table && (sw ? session == 1 : session == 0 && Said(r, cheats.c_str()));
                table = table && F::R().sets == 0;
            }
            const DispatchResult h = Dispatch(reg, guest, "help", {}, PolicyWith(&HeldCheck));
            int listed = 0;
            for (const std::string& said : h.replies)
                listed += said.starts_with("/set ") || said.starts_with("/reset ") ? 1 : 0;
            help = help && listed == (set || sw ? 2 : 0);
        }
    }
    check(table, "settings: a rule takes /set's right, a cheat row the cheats switch's, a host setting neither");
    check(help, "settings: /help lists /set and /reset for the holder of either right");
}

// A sender's two budgets over the real /set and /reset: every rule passes at once and the next line waits, whatever the
// spelling that reaches the command, while another command's budget is not touched; a new occupant starts full.
void BudgetCases(Checker& check, const Registry& reg) {
    SenderBudget budget;
    constexpr uint64_t kNow = 1000;
    const size_t rules = reg_ns::ServerRuleCount();
    const char* const spellings[] = {"set voice.distance_cm 1", "SET voice.distance_cm 1", "  set  x 1",
                                     "reset voice.distance_cm", "Reset x", "set"};
    bool whole = true;
    for (size_t i = 0; i < rules; ++i)
        whole = budget.Take(reg, spellings[i % (sizeof(spellings) / sizeof(spellings[0]))], kNow) && whole;
    check(rules == 14 && whole, "budget: one /set or /reset for every co-op rule passes at once");
    bool waits = true;
    for (const char* line : spellings) waits = !budget.Take(reg, line, kNow) && waits;
    check(waits, "budget: the next /set or /reset waits, in any spelling");
    check(budget.Take(reg, "help", kNow) && budget.Take(reg, "nosuch", kNow) && budget.Take(reg, "help", kNow) &&
              !budget.Take(reg, "help", kNow),
          "budget: the other commands keep their own three, spent or not by the rules");
    check(!budget.Take(reg, "set x 1", kNow + 2900) && budget.Take(reg, "set x 1", kNow + 3100),
          "budget: a rule's line comes back in three seconds");
    budget.Reset();
    check(budget.Take(reg, "set x 1", kNow + 3100) && budget.Take(reg, "set x 1", kNow + 3100),
          "budget: the slot's next occupant starts full");
}

// What a guest changes and what a value equal to the one in force does, on the voice range (a Server row), and the
// parsed value a typed row is given.
void GuestValueCases(Checker& check, const Registry& reg) {
    using F = Fakes<1>;
    const Caller guest{1, 7, false};
    const Caller host{0, 0, true};
    DispatchResult r = RunAs<1>(reg, "set voice.distance_cm 6000", SetResult::Saved, "6000", "4800", guest, nullptr,
                                "4800");
    check(r.ran && r.replies.empty() && F::R().sessionSets == 1 && F::R().sets == 0 && F::R().logged.size() == 1,
          "settings: a guest's /set holds for this game, never reaches the file's setter and gets no reply of its own");
    check(F::R().by == guest.slot, "settings: a guest's /set is given as his slot's change");
    r = RunAs<1>(reg, "reset voice.distance_cm", SetResult::Saved, "4800", "6000", guest, nullptr, "4800");
    check(r.ran && r.replies.empty() && F::R().sessionResets == 1 && F::R().resets == 0,
          "settings: a guest's /reset takes the row back to the file's value, not through the file's resetter");
    r = RunAs<1>(reg, "set voice.distance_cm 6000.0", SetResult::Saved, "6000", "6000", guest, nullptr, "4800");
    check(Said(r, "voice.distance_cm is now 6000.") && F::R().sessionSets == 0 && F::R().sets == 0 &&
              F::R().logged.empty(),
          "settings: a guest's /set of the value in force changes and records nothing");
    r = RunAs<1>(reg, "reset voice.distance_cm", SetResult::Saved, "4800", "4800", guest, nullptr, "4800");
    check(Said(r, "voice.distance_cm is back to 4800.") && F::R().sessionResets == 0 && F::R().resets == 0 &&
              F::R().logged.empty(),
          "settings: a guest's /reset of a row already at the file's value changes and records nothing");
    RunAs<1>(reg, "set voice.distance_cm 6000", SetResult::Saved, "6000", "6000", host, nullptr, "4800");
    check(F::R().sets == 1 && F::R().sessionSets == 0,
          "settings: the operator's /set of a value held for this game alone writes his file");
    r = RunAs<1>(reg, "set voice.distance_cm 6000", SetResult::Saved, "6000", "6000", host, nullptr, "6000");
    check(Said(r, "voice.distance_cm is now 6000.") && F::R().sets == 0 && F::R().logged.empty(),
          "settings: the operator's /set of the value in force and in his file writes nothing");

    const reg_ns::Row* sleep = reg_ns::rows::world_sleep_speedup.row;
    for (const Caller& caller : {guest, host}) {
        r = RunAs<1>(reg, "set world.sleep_speedup never ;any text", SetResult::Saved, "never", "everyone", caller,
                     sleep);
        check(F::R().setValue == "never" &&
                  (caller.isOperator ? Said(r, "world.sleep_speedup is now never.") : r.ran && r.replies.empty()) &&
                  F::R().logged.size() == 1 && F::R().logged[0].description == "/set world.sleep_speedup never",
              "settings: a typed row is given, told and recorded as the parsed value, never the typed text");
    }
    RunAs<1>(reg, "set world.backrooms off", SetResult::Saved, "0", "1", host, reg_ns::rows::world_backrooms.row);
    check(F::R().setValue == "0", "settings: a flag is given as 0 or 1");
}

}  // namespace

void SettingsCases(Checker& check) {
    const bool breakActionLog =
        coop::config::ResolveFlag(coop::config_registry::rows::selftest_break_action_log);
    Registry reg;
    check(RegisterBuiltins(reg) && settings::Register(reg, Fakes<1>::MakePorts()), "settings: the two roots register");
    check(reg.FindRoot("set", nullptr) != nullptr && reg.FindRoot("reset", nullptr) != nullptr,
          "settings: /set and /reset are roots");
    {
        const CommandSpec* set = reg.FindRoot("set", nullptr);
        const CommandSpec* reset = reg.FindRoot("reset", nullptr);
        const NodeDecl* node = reg.FindNode("multivoid.set");
        check(set != nullptr && reset != nullptr && reg.NodeOf(*set) == "multivoid.set" &&
                  reg.NodeOf(*reset) == "multivoid.set" && node != nullptr &&
                  !node->defaultGranted && reg.FindNode("multivoid.reset") == nullptr,
              "settings: /reset names /set's node, which is declared and not granted by default");
        check(set != nullptr && reg.Usage(*set) == "/set <setting> <value...>" && reset != nullptr &&
                  reg.Usage(*reset) == "/reset <setting>",
              "settings: the usage lines name the setting and the value");
    }

    SetCases(check, reg, breakActionLog);
    ResetCases(check, reg);
    RefusalCases(check, reg);
    CallerRowCases(check, reg);
    RightCases(check, reg);
    BudgetCases(check, reg);
    GuestValueCases(check, reg);

    {
        Fakes<1>::R() = Rec{};
        const DispatchResult r =
            Dispatch(reg, Caller{1, 7, false}, "set voice.distance_cm 6000", {}, PolicyWith(&DenyAll));
        check(!r.ran && Fakes<1>::R().sets == 0 && Fakes<1>::R().validValue.empty(),
              "settings: a caller the permission check refuses reaches no setter");
    }
    {
        Registry other;
        check(RegisterBuiltins(other) && settings::Register(other, Fakes<2>::MakePorts()),
              "settings: a second registry registers");
        Fakes<1>::R() = Rec{};
        Fakes<2>::R() = Rec{};
        const DispatchResult a =
            Dispatch(reg, Caller{0, 0, true}, "set voice.distance_cm 1", {}, PolicyWith(&AllowAll));
        const DispatchResult b =
            Dispatch(other, Caller{0, 0, true}, "reset voice.distance_cm", {}, PolicyWith(&AllowAll));
        check(a.ran && b.ran && Fakes<1>::R().sets == 1 && Fakes<1>::R().resets == 0 &&
                  Fakes<2>::R().sets == 0 && Fakes<2>::R().resets == 1,
              "settings: two registries with different ports each call their own");
    }
}

}  // namespace coop::commands

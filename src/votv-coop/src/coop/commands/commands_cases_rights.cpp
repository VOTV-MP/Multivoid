// coop/commands/commands_cases_rights.cpp -- the cases of `/mv user <who> rights` (mv_rights.cpp): what each word
// writes, that the reply says what is in force afterwards, who may be named and who may give, and that every line
// of the table names a declared node. Fake ports over an in-memory store; the fake apply plans as the host's Apply
// does and the fake allows reads the model that plan published. Called from RunSelftest.

#include "coop/commands/command_dispatcher.h"
#include "coop/commands/command_registry.h"
#include "coop/commands/commands_selftest.h"
#include "coop/commands/moderation_commands.h"
#include "coop/commands/mute_commands.h"
#include "coop/commands/mv_commands.h"
#include "coop/commands/settings_commands.h"
#include "coop/permissions/permission_edit.h"
#include "coop/permissions/resolution.h"
#include "coop/permissions/rights_lines.h"
#include "coop/permissions/rights_view.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace coop::commands {
namespace {

namespace perm = coop::permissions;

constexpr int64_t kNow = 1'700'000'000;

std::string Id(char c) { return std::string(32, c); }

struct Store {
    std::vector<perm::HolderText> texts;
    perm::Model live;
    int applies = 0;
    std::string description;
    std::vector<std::pair<int, std::string>> told;
};

Store& S() {
    static Store store;
    return store;
}

perm::ContextSet Subject() {
    perm::ContextSet s;
    s.Add("mode", "listen");
    return s;
}

perm::host::ApplyResult FakeApply(const perm::HolderKey& key,
                                  const std::function<bool(perm::Model&, std::string*)>& change, bool callerIsOwner,
                                  const std::vector<std::string>& nodes, const perm::Action& action) {
    Store& s = S();
    ++s.applies;
    s.description = action.description;
    perm::host::ApplyResult out;
    const perm::EditPlan plan = perm::PlanEdit(s.texts, key, change, callerIsOwner, Id('a'), Subject(), kNow, nodes);
    if (plan.result == perm::EditResult::NoChange) {
        out.outcome = perm::host::ApplyOutcome::NoChange;
        out.replies = {"No change."};
        s.live = plan.candidate;
    } else if (plan.result == perm::EditResult::Changed) {
        const bool group = key.kind == perm::HolderKind::Group;
        size_t at = s.texts.size();
        for (size_t i = 0; i < s.texts.size(); ++i)
            if (s.texts[i].group == group && s.texts[i].stem == key.name) at = i;
        if (plan.deleteFile) {
            if (at != s.texts.size()) s.texts.erase(s.texts.begin() + static_cast<std::ptrdiff_t>(at));
        } else if (at != s.texts.size()) {
            s.texts[at].text = plan.text;
        } else {
            s.texts.push_back({key.name, group, plan.text});
        }
        out.outcome = perm::host::ApplyOutcome::Changed;
        out.replies = {"Done: " + action.description};
        s.live = plan.candidate;
    } else {
        out.outcome = perm::host::ApplyOutcome::Refused;
        out.replies = {plan.why};
    }
    return out;
}

bool FakeAllows(std::string_view playerId, std::string_view node, bool defaultGranted, bool owner) {
    perm::Checker checker(S().live);
    const auto resolved = checker.Get(playerId, Subject(), kNow);
    const perm::Decision d = perm::Evaluate(*resolved, node, owner);
    return d.value == perm::Tristate::Undefined ? defaultGranted : d.value == perm::Tristate::True;
}

mv::Ports MakePorts() {
    mv::Ports p;
    p.hosted = [] { return true; };
    p.apply = &FakeApply;
    p.live = []() -> const perm::Model& { return S().live; };
    p.storeBroken = [] { return false; };
    p.sealedRefusal = [] { return std::string_view(); };
    p.recordNick = [](std::string_view id) { return id == Id('e') ? std::string("Eve") : std::string(); };
    p.allows = &FakeAllows;
    p.hostHoldsLog = [] { return false; };
    p.now = [] { return kNow; };
    p.notify = [](const Caller& to, std::string_view line) { S().told.emplace_back(to.slot, std::string(line)); };
    return p;
}

PlayerView Seat(int slot, unsigned no, const char* nick, const std::string& id) {
    PlayerView v;
    v.slot = slot;
    v.playerNo = no;
    v.nick = nick;
    v.playerId = id;
    v.generation = static_cast<uint32_t>(slot + 4);
    v.worldReady = true;
    return v;
}

// The host, Bobby, Cy and Dee; only Dee holds the notify node.
std::vector<PlayerView> Seated() {
    return {Seat(0, 1, "Host", Id('a')), Seat(1, 2, "Bobby", Id('b')), Seat(2, 5, "Cy", Id('c')),
            Seat(3, 6, "Dee", Id('d'))};
}

Policy AllHeld() {
    Policy p;
    p.check = [](const Caller&, std::string_view, bool) { return true; };
    p.holds = [](std::string_view id, std::string_view, bool) { return id == Id('d'); };
    p.known = [](std::string_view) { return true; };
    p.nowSeconds = [] { return static_cast<long long>(kNow); };
    return p;
}

Caller Console() {
    Caller c{0, 0, true};
    c.playerId = Id('a');
    return c;
}

DispatchResult Run(const Registry& reg, const std::string& line, const Caller& who = Console()) {
    S().applies = 0;
    S().told.clear();
    return Dispatch(reg, who, line, Seated(), AllHeld());
}

// Cy's answer on a node whose default is no: yes when an entry gives it.
bool Given(const char* node) { return FakeAllows(Id('c'), node, false, false); }

// Cy's answer on a node whose default is yes: no when an entry takes it.
bool Kept(const char* node) { return FakeAllows(Id('c'), node, true, false); }

bool Has(const DispatchResult& r, const std::string& line) {
    for (const std::string& reply : r.replies)
        if (reply == line) return true;
    return false;
}

bool Only(const DispatchResult& r, const std::string& line) { return r.replies.size() == 1 && r.replies[0] == line; }

const std::string kWhoCy = "Rights of Cy #5 (cccccccc): ";

std::string Still(const char* may, const char* line) {
    return std::string("Cy still ") + may + " " + line + ": a timed, group, context or wildcard entry decides.";
}

void TableCases(Checker& check) {
    Registry reg;
    check(RegisterBuiltins(reg) && moderation::Register(reg, moderation::Ports{}) &&
              mute::Register(reg, mute::Ports{}) && settings::Register(reg, settings::Ports{}) &&
              mv::Register(reg, MakePorts()),
          "rights: the trees register");
    bool declared = true, usual = true;
    for (const perm::rights::Line& line : perm::rights::kLines) {
        const NodeDecl* node = reg.FindNode(line.node);
        declared = declared && node != nullptr;
        if (node != nullptr && line.usual != perm::rights::Usual::Settings)
            usual = usual && node->defaultGranted == (line.usual == perm::rights::Usual::Yes);
    }
    check(declared, "rights: every line of the table names a declared node");
    check(usual, "rights: every line's usual answer is its node's declared default");
    namespace grants = perm::grants;
    bool bits = true, worded = true;
    for (const perm::rights::Line& line : perm::rights::kLines) {
        const grants::Entry& e = grants::kProjected[static_cast<size_t>(line.bit)];
        bits = bits && std::string_view(e.node) == line.node &&
               (e.origin != grants::Origin::Gameplay ||
                e.defaultGranted == (line.usual == perm::rights::Usual::Yes));
        const bool cheats = line.part == perm::rights::Part::Cheats;
        worded = worded && line.label != nullptr && *line.label != '\0' && (line.phrase == nullptr) == cheats;
    }
    check(bits, "rights: every line's bit is its node's, with the line's usual answer");
    check(worded, "rights: every line has a label, and every line but the cheats has what a guest is told");
    const NodeDecl* own = reg.FindNode("multivoid.mv.user.rights");
    check(own != nullptr && !own->defaultGranted &&
              own->description == "Giving this does nothing: only the host gives and takes rights.",
          "rights: the leaf's node says that giving it does nothing");
}

// What a guest is told between two words of bits (coop/permissions/rights_told).
void ToldCases(Checker& check) {
    namespace R = perm::rights;
    const uint32_t kick = R::BitOf(*R::Find("kick")), mute = R::BitOf(*R::Find("mute")),
                   print = R::BitOf(*R::Find("print"));
    const uint32_t usual = R::UsualBits();
    check(usual == (print | R::BitOf(*R::Find("tool-remove")) | R::BitOf(*R::Find("tool-change"))),
          "rights: usually held are the printer and the two tool gun lines");
    const R::Change same = R::ChangeOf(usual, usual);
    check(same.given == 0 && same.taken == 0, "rights: the same bits tell nothing");
    const R::Change given = R::ChangeOf(usual, usual | kick | mute);
    check(given.given == (kick | mute) && given.taken == 0, "rights: two rights given are told together");
    const R::Change taken = R::ChangeOf(usual, usual & ~print);
    check(taken.given == 0 && taken.taken == print, "rights: a usual right taken is told as taken");
    const R::Change both = R::ChangeOf(usual, (usual & ~print) | kick);
    check(both.given == kick && both.taken == print, "rights: a gift and a loss in one change are both told");
    const uint32_t others = R::BitOf(*R::Find("cheats")) | 1u << static_cast<uint32_t>(perm::grants::Projected::Tp) |
                            1u << static_cast<uint32_t>(perm::grants::Projected::PlateHide);
    const R::Change quiet = R::ChangeOf(0, others);
    check(quiet.given == 0 && quiet.taken == 0, "rights: the cheats, the teleport and the plate are not told here");
}

// The host's page over fake stores (coop/permissions/rights_view): each row is a line, the player's own entry and the
// default group's, then the word a press writes and the answer after it, which is always the other one.
void PressCases(Checker& check) {
    namespace R = perm::rights;
    namespace V = perm::rights_view;
    enum class E : uint8_t { None, Yes, No };
    struct Row {
        const char* token;
        E own, group;
        const char* word;
        bool after;
    };
    constexpr Row kRows[] = {
        {"kick", E::None, E::None, "yes", true},    {"kick", E::Yes, E::None, "default", false},
        {"kick", E::None, E::Yes, "no", false},     {"kick", E::Yes, E::Yes, "no", false},
        {"kick", E::Yes, E::No, "default", false},  {"kick", E::No, E::None, "yes", true},
        {"kick", E::No, E::Yes, "default", true},   {"kick", E::No, E::No, "yes", true},
        {"print", E::None, E::None, "no", false},   {"print", E::None, E::No, "yes", true},
        {"print", E::Yes, E::No, "default", false}, {"print", E::No, E::No, "yes", true},
        {"print", E::No, E::None, "default", true}, {"print", E::No, E::Yes, "default", true},
    };
    const std::string id = Id('c');
    bool words = true, turned = true, read = true;
    for (const Row& row : kRows) {
        const R::Line& line = *R::Find(row.token);
        const size_t at = static_cast<size_t>(&line - R::kLines);
        perm::Model model;
        if (row.group != E::None)
            model.SetNode(perm::HolderKind::Group, "default", perm::Node{line.node, row.group == E::Yes});
        if (row.own != E::None) model.SetNode(perm::HolderKind::User, id, perm::Node{line.node, row.own == E::Yes});
        const V::State before = V::Read(model, id, Subject(), kNow)[at];
        const bool usual = line.usual == R::Usual::Yes;
        const bool held = row.own != E::None ? row.own == E::Yes : row.group != E::None ? row.group == E::Yes : usual;
        read = read && before.inForce == held && before.without == (row.group != E::None ? row.group == E::Yes : usual) &&
               (before.own == perm::grants::OwnAnswer::Unset) == (row.own == E::None);
        const std::string word = V::PressWord(before.inForce, before.without);
        words = words && word == row.word;
        if (word == "default") model.UnsetNode(perm::HolderKind::User, id, perm::Node{line.node, true});
        else model.SetNode(perm::HolderKind::User, id, perm::Node{line.node, word == "yes"});
        turned = turned && V::Read(model, id, Subject(), kNow)[at].inForce == row.after && row.after != before.inForce;
    }
    check(read, "rights: a line reads in force, the player's own entry and the answer without it");
    check(words, "rights: a press writes default only when the answer without the own entry is the wanted one");
    check(turned, "rights: every press turns the answer over");
    perm::Model bound;
    perm::Node context{"multivoid.kick", true};
    context.contexts.Add("mode", "listen");
    bound.SetNode(perm::HolderKind::User, id, context);
    const V::State other = V::Read(bound, id, Subject(), kNow)[0];
    check(other.inForce && other.without && other.own == perm::grants::OwnAnswer::Unset,
          "rights: an entry bound to a context is not the page's own, and stays without it");
    check(V::OtherReply({"Done: x", "Rights of Cy: kick no.", "Cy still may kick."}) == "Cy still may kick." &&
              V::OtherReply({"No change.", "Rights of Cy: kick yes."}).empty() &&
              V::OtherReply({"Only the host gives and takes rights."}) == "Only the host gives and takes rights.",
          "rights: the reply line is the last that says something else than done and the summary");
    check(V::OtherReplies({"Done: x", "Rights of Cy: clear.", "Cy still may ban.", "Cy still may mute."}) ==
                  "Cy still may ban.\nCy still may mute." &&
              V::OtherReplies({"Done: x", "Rights of Cy: clear."}).empty(),
          "rights: what a take-back leaves is every such line, and none when the take-back is whole");
}

// The cheats switch is given by an entry that names it: no wildcard gives or takes it, in the check or on the page.
void NamedOnlyCases(Checker& check) {
    namespace R = perm::rights;
    namespace V = perm::rights_view;
    const R::Line& line = *R::Find("cheats-switch");
    const size_t at = static_cast<size_t>(&line - R::kLines);
    const std::string id = Id('c');
    const auto answer = [&](const char* node, bool value, bool owner) {
        perm::Model model;
        model.SetNode(perm::HolderKind::User, id, perm::Node{node, value});
        return perm::Evaluate(*perm::Resolve(model, id, Subject(), kNow), line.node, owner).value;
    };
    bool wild = true;
    for (const char* node : {"*", "multivoid.*", "multivoid.set.*"}) {
        wild = wild && answer(node, true, false) == perm::Tristate::Undefined &&
               answer(node, false, true) == perm::Tristate::True;
        perm::Model model;
        model.SetNode(perm::HolderKind::User, id, perm::Node{node, true});
        const V::State page = V::Read(model, id, Subject(), kNow)[at];
        wild = wild && !page.inForce && !page.without && std::string_view(V::PressWord(page.inForce, page.without)) == "yes";
    }
    check(wild, "rights: no wildcard gives the cheats switch or takes it from the host, and the page shows it not held");
    perm::Model named;
    named.SetNode(perm::HolderKind::User, id, perm::Node{"multivoid.*", false});
    named.SetNode(perm::HolderKind::User, id, perm::Node{line.node, true});
    check(answer(line.node, true, false) == perm::Tristate::True && answer(line.node, false, true) == perm::Tristate::False &&
              V::Read(named, id, Subject(), kNow)[at].inForce,
          "rights: an entry that names the cheats switch gives it and takes it");
}

void WriteCases(Checker& check, const Registry& reg) {
    S() = Store{};
    const std::string cy = Id('c');
    DispatchResult r = Run(reg, "mv user #5 rights kick yes");
    check(Has(r, "Done: /mv user " + cy + " rights kick yes") && Has(r, kWhoCy + "kick yes.") &&
              r.replies.size() == 2 && Given("multivoid.kick") && !Given("multivoid.ban") &&
              S().told.size() == 1 && S().told[0].first == 3 &&
              S().description == "/mv user " + cy + " rights kick yes",
          "rights: a line yes writes one entry, is logged and told, and the reply names number and short id");
    r = Run(reg, "mv user #5 rights run");
    check(Has(r, kWhoCy + "run.") && Given("multivoid.kick") && Given("multivoid.ban") && Given("multivoid.mute") &&
              Given("multivoid.cremate") && Given("multivoid.tphere") && Given("multivoid.set") &&
              !Given("multivoid.set.cheats") && r.replies.size() == 2,
          "rights: run gives every line that runs the session, the cheats switch not among them");
    check(Run(reg, "mv user #5 rights run").replies.size() == 2 && S().told.empty(),
          "rights: run again changes nothing and still says so");
    r = Run(reg, "mv user #5 rights print no");
    check(Has(r, kWhoCy + "print no.") && !Kept("multivoid.printer.use") && r.replies.size() == 2,
          "rights: a line no writes a no");
    r = Run(reg, "mv user #5 rights print default");
    check(Kept("multivoid.printer.use") && r.replies.size() == 2, "rights: default removes the entry");
    r = Run(reg, "mv user #5 rights kick default");
    check(!Given("multivoid.kick") && r.replies.size() == 2, "rights: default takes a moderation yes away");

    // A timed yes over a permanent no, and clear's limits.
    Run(reg, "mv user Cy permission settemp multivoid.kick true 1h");
    r = Run(reg, "mv user #5 rights kick no");
    check(Has(r, Still("may", "kick")) && r.replies.size() == 3, "rights: a timed yes under kick no is said");
    r = Run(reg, "mv user #5 rights kick default");
    check(Has(r, Still("may", "kick")), "rights: and under kick default");

    S() = Store{};
    Run(reg, "mv user #5 rights run");
    Run(reg, "mv user #5 rights kick no");
    Run(reg, "mv user Cy permission settemp multivoid.ban true 1h");
    Run(reg, "mv user Cy permission set multivoid.mute true mode=listen");
    r = Run(reg, "mv user #5 rights clear");
    const bool cleared = !Given("multivoid.cremate") && !Given("multivoid.tphere") && !Given("multivoid.kick") &&
                         Given("multivoid.ban") && Given("multivoid.mute");
    check(cleared && Has(r, kWhoCy + "clear.") && Has(r, Still("may", "ban")) && Has(r, Still("may", "mute")) &&
              r.replies.size() == 4,
          "rights: clear removes the permanent yes entries and says which lines still answer yes");
    bool kickNoStays = false;
    const perm::Holder* left = S().live.FindUser(Id('c'));
    if (left != nullptr)
        for (const perm::Node& n : left->nodes.Nodes())
            kickNoStays = kickNoStays || (n.key == "multivoid.kick" && !n.value);
    check(kickNoStays, "rights: clear leaves a no");

    S() = Store{};
    Run(reg, "mv user Cy permission set multivoid.kick false mode=listen");
    check(Has(Run(reg, "mv user #5 rights kick yes"), Still("may not", "kick")),
          "rights: a context no over kick yes is said");

    S() = Store{};
    r = Run(reg, "mv user " + Id('e') + " rights kick yes");
    check(Has(r, "Rights of Eve (eeeeeeee): kick yes.") && FakeAllows(Id('e'), "multivoid.kick", false, false),
          "rights: an absent player is named by full id, and has no number");
}

void WhoCases(Checker& check, const Registry& reg) {
    const std::string bobby = "Rights are given by number: Bobby is #2 (bbbbbbbb).";
    const std::string host = "The host holds every right.";
    S() = Store{};
    for (const std::string& who : {std::string("Bobby"), std::string("bobby"), std::string("Bob"),
                                   std::string("bbbbbbbb")})
        check(Only(Run(reg, "mv user " + who + " rights run"), bobby) && S().applies == 0,
              "rights: a name or a part of one gives nothing, and the answer is the number to use");
    check(Only(Run(reg, "mv user Zed rights run"), "No player matches 'Zed'.") && S().applies == 0,
          "rights: a name nobody carries is answered as `mv user` answers it");
    check(Only(Run(reg, "mv user y rights run"), "'y' matches several players: Bobby (#2), Cy (#5).") &&
              S().applies == 0,
          "rights: a name several carry is answered as `mv user` answers it");
    check(!Run(reg, "mv user @s rights run").ran && S().applies == 0, "rights: a selector names nobody");
    for (const std::string& who : {std::string("Host"), std::string("#1"), Id('a')})
        check(Only(Run(reg, "mv user " + who + " rights run"), host) && S().applies == 0,
              "rights: the host is not given rights");
    check(Run(reg, "mv user " + Id('b') + " rights run").replies.size() == 2 &&
              FakeAllows(Id('b'), "multivoid.kick", false, false),
          "rights: a full id names its player");
}

void WordCases(Checker& check, const Registry& reg) {
    const std::string usage =
        "Cy #5 (cccccccc): use rights <line> yes|no|default, rights run or rights clear. Lines: kick, ban, mute, "
        "cremate, bring, rules, cheats-switch, print, tool-remove, tool-change, cheats.";
    S() = Store{};
    for (const char* words : {"kik yes", "kick", "kick maybe", "run yes", "clear no"})
        check(Only(Run(reg, std::string("mv user #5 rights ") + words), usage) && S().applies == 0,
              "rights: words that are no edit list the lines and write nothing");
}

void GuestCases(Checker& check, const Registry& reg) {
    S() = Store{};
    Caller bob{1, 5, false};
    bob.playerId = Id('b');
    for (const char* words : {"kick yes", "run", "clear"})
        check(Only(Run(reg, std::string("mv user #5 rights ") + words, bob),
                   "Only the host gives and takes rights.") &&
                  S().applies == 0 && S().texts.empty(),
              "rights: a guest holding every node gives nothing");
}

// Only the host newly gives a right no wildcard gives (coop/permissions/explicit_only): a friend who may edit everything
// else may keep, shorten or take such an entry, never give one.
void NamedGiveCases(Checker& check, const Registry& reg) {
    S() = Store{};
    Caller bob{1, 5, false};
    bob.playerId = Id('b');
    const std::string only(perm::rights::kOnlyHostGives);
    const char* const node = perm::kCheatsSwitchNode;
    const auto refused = [&](const char* words) { return Only(Run(reg, words, bob), only); };
    const auto taken = [&](const char* words) { return !Only(Run(reg, words, bob), only) && S().applies == 1; };
    Run(reg, "mv creategroup helpers");
    Run(reg, "mv user #5 parent add helpers");
    check(refused("mv user #5 permission set multivoid.set.cheats true") &&
              refused("mv user #5 permission settemp multivoid.set.cheats true 1h") && !Given(node),
          "rights: a guest who edits a user gives the cheats switch neither for good nor for a time");
    check(refused("mv group helpers permission set multivoid.set.cheats true") &&
              refused("mv group helpers permission settemp multivoid.set.cheats true 1h") && !Given(node),
          "rights: a guest who edits a group gives its members no cheats switch");
    check(taken("mv user #5 permission set multivoid.kick true") && Given("multivoid.kick"),
          "rights: a guest's edit of another node stands");
    Run(reg, "mv user #5 permission settemp multivoid.set.cheats true 1h");
    check(refused("mv user #5 permission settemp multivoid.set.cheats true 2h") &&
              refused("mv user #5 permission set multivoid.set.cheats true") &&
              taken("mv user #5 permission settemp multivoid.set.cheats true 30m") && Given(node),
          "rights: a guest makes a timed cheats switch no longer and no permanent one, and may shorten it");
    Run(reg, "mv user #5 permission set multivoid.set.cheats true");
    check(refused("mv user #5 permission set multivoid.set.cheats true mode=listen") &&
              taken("mv user #5 permission set multivoid.set.cheats false") &&
              taken("mv user #5 permission unsettemp multivoid.set.cheats") && !Given(node),
          "rights: a guest adds no context's entry, and takes the switch away");
}

}  // namespace

void RightsCases(Checker& check) {
    TableCases(check);
    ToldCases(check);
    PressCases(check);
    NamedOnlyCases(check);
    Registry reg;
    check(RegisterBuiltins(reg) && mv::Register(reg, MakePorts()), "rights: the tree registers");
    WriteCases(check, reg);
    WhoCases(check, reg);
    WordCases(check, reg);
    GuestCases(check, reg);
    NamedGiveCases(check, reg);
    S() = Store{};
}

}  // namespace coop::commands

// coop/commands/mv_rights.cpp -- `/mv user <who> rights`: the host gives or takes a named right of one player. A
// line of coop/permissions/rights_lines with yes, no or default; `run`, every line that helps run the session; or
// `clear`, the permanent yes entries of the table. Each is one edit of the player's holder, and the reply says what
// is in force afterwards, since a timed, group, context or wildcard entry may decide against the entry written.
//
// Only the host gives and takes rights: the leaf has a node as every leaf does, and the handler refuses a caller
// who is not the operator whatever it holds. The player is named by number, full id or whole name, never by part of
// one: a right given to the wrong person is not noticed for a long time. Private to the folder.

#include "mv_edit.h"

#include "coop/commands/command_dispatcher.h"
#include "coop/permissions/rights_lines.h"
#include "coop/text/name_filter.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace coop::commands::mv {
namespace {

namespace perm = coop::permissions;
namespace rights = coop::permissions::rights;

constexpr const char* kHostOnly = "Only the host gives and takes rights.";

// Whether `word` is a full player id, in either case.
bool IsFullId(const std::string& word) {
    return word.size() == 32 && std::all_of(word.begin(), word.end(), [](char c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
           });
}

bool SameName(const std::string& a, const std::string& b) {
    return coop::text::FoldForMatch(a) == coop::text::FoldForMatch(b);
}

// The player the leaf acts on, as a reply names him.
struct Who {
    std::string id;
    std::string nick;   // empty for an id no record names
    std::string label;  // "Bob #2 (bbbbbbbb)"; offline, without a number
};

// Who `ctx` names, or false with `*refusal`.
bool FindWho(const Ports& p, const Context& ctx, Who* out, std::string* refusal) {
    const TargetResult& t = ctx.targets[0];
    const std::string& word = ctx.texts[0];
    const PlayerView* seat = nullptr;
    std::string hostId;
    for (const PlayerView& v : ctx.players) {
        if (!t.slots.empty() && v.slot == t.slots[0]) seat = &v;
        if (v.slot == 0) hostId = v.playerId;
    }
    out->id = seat != nullptr ? seat->playerId : t.offlineId;
    out->nick = seat != nullptr ? seat->nick
                                : (p.recordNick != nullptr ? p.recordNick(out->id) : std::string());

    const bool byName = !out->nick.empty() && SameName(word, out->nick);
    if (!(word.size() > 1 && word[0] == '#') && !IsFullId(word) && !byName) {
        *refusal = "Give the whole name, #number or the full id.";
        return false;
    }
    if ((seat != nullptr && seat->slot == 0) || (!hostId.empty() && out->id == hostId)) {
        *refusal = "The host holds every right.";
        return false;
    }
    if (out->id.empty()) {
        *refusal = out->nick + "'s identity is not proved yet.";
        return false;
    }
    out->label = out->nick.empty() ? ShortId(out->id) : out->nick;
    if (seat != nullptr) out->label += " #" + std::to_string(seat->playerNo);
    if (!out->nick.empty()) out->label += " (" + ShortId(out->id) + ")";

    // A name alone says which of those who have carried it only while one has: an old friend who is away and a
    // stranger who took the name look the same in the list of who is here.
    if (byName && seat != nullptr && p.seenNames != nullptr) {
        for (const SeenName& seen : p.seenNames()) {
            if (seen.id == out->id || !SameName(seen.nick, word)) continue;
            const std::string number = "#" + std::to_string(seat->playerNo);
            *refusal = "Another " + out->nick + " has played here (" + ShortId(seen.id) + "). The one here now is " +
                       number + " (" + ShortId(out->id) + "): use " + number + " only if you mean them.";
            return false;
        }
    }
    return true;
}

void RemoveEntry(perm::Model& copy, const perm::HolderKey& key, const char* node) {
    perm::Node n;
    n.key = node;
    copy.UnsetNode(key.kind, key.name, n);
}

void WriteEntry(perm::Model& copy, const perm::HolderKey& key, const char* node, bool value) {
    perm::Node n;
    n.key = node;
    n.value = value;
    copy.SetNode(key.kind, key.name, n);
}

// Every permanent, context-free yes of the table's nodes goes; a no, a timed and a context entry stay.
void ClearYes(perm::Model& copy, const perm::HolderKey& key) {
    const perm::Holder* user = copy.FindUser(key.name);
    if (user == nullptr) return;
    // Copied first: unsetting changes the holder the loop would walk.
    const std::vector<perm::Node> nodes = user->nodes.Nodes();
    for (const perm::Node& n : nodes) {
        if (!n.value || n.expiry != 0 || !n.contexts.Empty()) continue;
        for (const rights::Line& line : rights::kLines)
            if (n.key == line.node) copy.UnsetNode(key.kind, key.name, n);
    }
}

// Asks again for every line the edit touched and says which of them answer otherwise. `answer` is empty for `run`.
void TellTruth(const Ports& p, Context& ctx, const Who& who, const std::string& what, const std::string& answer) {
    if (p.allows == nullptr) return;
    const bool clearing = what == "clear" || answer == "default";
    for (const rights::Line& line : rights::kLines) {
        if (what == "run" && !line.inRun) continue;
        if (what != "run" && what != "clear" && what != line.token) continue;
        // Back to the usual answer: a line that runs the session and still says yes is worth a word.
        if (clearing && line.part != rights::Part::Moderation && line.part != rights::Part::Together) continue;
        const bool asked = !clearing && answer != "no";
        const NodeDecl* decl = ctx.registry.FindNode(line.node);
        if (p.allows(who.id, line.node, decl != nullptr && decl->defaultGranted, false) == asked) continue;
        ctx.Reply((who.nick.empty() ? ShortId(who.id) : who.nick) +
                  (asked ? " still may not " : " still may ") + line.token +
                  ": a timed, group, context or wildcard entry decides.");
    }
}

void RightsHandler(const Ports& p, Context& ctx) {
    if (!ctx.caller.isOperator) { ctx.Reply(kHostOnly); return; }
    if (!p.hosted()) { ctx.Reply(kNoSession); return; }
    Who who;
    std::string refusal;
    if (!FindWho(p, ctx, &who, &refusal)) { ctx.Reply(refusal); return; }

    const std::string what = Lowered(ctx.texts[1]);
    const std::string answer = ctx.given[2] ? Lowered(ctx.texts[2]) : std::string();
    const bool word = what == "run" || what == "clear";
    const bool valid = word ? answer.empty()
                            : rights::Find(what) != nullptr &&
                                  (answer == "yes" || answer == "no" || answer == "default");
    if (!valid) {
        ctx.Reply(who.label + ": use rights <line> yes|no|default, rights run or rights clear. Lines: " +
                  rights::Tokens() + ".");
        return;
    }

    Edit edit;
    if (!HolderOf(p, ctx, true, &edit, &refusal)) { ctx.Reply(refusal); return; }
    const std::string words = what + (answer.empty() ? std::string() : " " + answer);
    edit.canonical = "user " + edit.key.name + " rights " + words;
    const perm::HolderKey key = edit.key;
    edit.change = [=](perm::Model& copy, std::string*) {
        if (what == "clear") {
            ClearYes(copy, key);
            return true;
        }
        for (const rights::Line& line : rights::kLines) {
            if (what == "run" ? !line.inRun : what != line.token) continue;
            RemoveEntry(copy, key, line.node);
            if (answer != "default") WriteEntry(copy, key, line.node, answer != "no");
        }
        return true;
    };

    const perm::host::ApplyOutcome outcome = RunEdit(p, ctx, std::move(edit));
    if (outcome != perm::host::ApplyOutcome::Changed && outcome != perm::host::ApplyOutcome::NoChange) return;
    ctx.Reply("Rights of " + who.label + ": " + words + ".");
    TellTruth(p, ctx, who, what, answer);
}

}  // namespace

CommandSpec RightsSpec(const Ports& p) {
    CommandSpec c;
    c.name = "rights";
    c.description = "Gives or takes named rights. Only the host can.";
    c.nodeDescription = "Giving this does nothing: only the host gives and takes rights.";
    c.args = {{"right", ArgKind::Word, false}, {"answer", ArgKind::Word, true}};
    c.handler = [p](Context& ctx) { RightsHandler(p, ctx); };
    c.qualifiers.push_back({"offline", QualKind::GateOffline, std::string()});
    c.qualifiers.push_back({"notify", QualKind::Notify, kAdminLogNode});
    return c;
}

}  // namespace coop::commands::mv

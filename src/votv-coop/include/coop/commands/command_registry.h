// coop/commands/command_registry.h -- the commands as a tree of verbs, and the permission nodes
// they declare.
//
// Engine-free (no ue_wrap include). A command may hold sub-verbs, each with its own node
// `<parent's node>.<word>` (LuckPerms' per-sub-command nodes; EssentialsX derives the base node
// from the command's name). Only a spec WITH a handler declares its node: a spec without one is a
// path word whose derived node its sub-verbs build on and nothing asks about. The registry is THE
// declaration of every command node: a node is declared once, here, and the dispatcher asks the
// policy about it.
//
// The production registry has one owner and is filled once at start; a handler is a function
// object that captures what it calls, the registry is static data.

#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <set>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace coop::commands {

enum class ArgKind : uint8_t {
    Word,
    Player,   // one player (ResolveTarget with one = true)
    PlayerOrId,  // one seated player, or, when none matches and the word is 32 hex, that id as an
                 // OFFLINE target
    Players,  // one or more
    Integer,  // a signed decimal into a long long; a leading `+` before a digit is skipped
    Rest,     // the RAW remainder of the line from its first word, trailing spaces removed; last only
    // The three kinds below are parsed by command_args. Register refuses a Contexts argument that
    // is not last and optional, and treats an optional Boolean immediately followed by a required
    // Duration or Integer as no "optional one" for the rule that a required argument may not
    // follow an optional one (no Boolean word parses as either, so the look-ahead reads them).
    Boolean,   // `true` or `false`; an optional one is taken only when the word is one of the two
    Duration,  // a LuckPerms duration or an epoch second, as an absolute expiry (integers[i]); an
               // optional one is taken when the word has a duration's shape, then its value is judged
    Contexts,  // every remaining word, each `key=value` (Context::contexts); last and optional
    Muted,     // one word naming a muted player: parsed as a Word, the handler matches it against the mute
               // records; completion offers the muted players, those who are away too
};

struct ArgSpec {
    std::string name;
    ArgKind kind;
    bool optional = false;
    // A Player / PlayerOrId target that is slot 0 is refused: the host is the server, it cannot be
    // acted on ("That is the host -- it cannot be <pastTense>.").
    bool notHost = false;
    // A Duration that also takes the word `forever`: an expiry of 0, which is no end.
    bool allowForever = false;
};

// What a command checks about its target before the handler runs, each a node
// `<the spec's node>.<name>` declared with the spec (default false); a Notify qualifier that carries
// its own `node` declares nothing and asks that declared non-command node instead.
enum class QualKind : uint8_t {
    GateOffline,  // acting on a player who is not seated needs `.offline`
    Exempt,       // a target that holds `.exempt` explicitly cannot be acted on
    Notify,       // the seated players that hold `.notify` are told (Context::notifySlots)
};

struct Qualifier {
    std::string name;  // the node's last word: `offline`, `exempt`, `notify`
    QualKind kind;
    // Notify only: a node `Registry::DeclareNode` declared (a non-command node), asked in place of
    // `<the spec's node>.<name>`; such a qualifier declares no node of its own. Register refuses it
    // on any other kind, and when it names a node DeclareNode did not declare.
    std::string node;
};

// On a ROOT command. `presetWords` is split by SplitLine and put before the typed words that
// follow the alias (`/day` = {"day", "set day"} on `time` runs `time set day ...`).
struct Alias {
    std::string name;
    std::string presetWords;
};

struct Context;
// A handler captures what it calls; a domain's bindings live in the handler, never in a file static.
using Handler = std::function<void(Context& ctx)>;

struct CommandSpec {
    std::string name;                // 1..32 of [a-z0-9]
    std::vector<Alias> aliases;      // root specs only
    bool defaultGranted = false;
    std::string description;
    // What the spec's own node is declared with in the permission editor, when it must say more than the /help line
    // does (a trust grant). Null: the node takes `description`. A string literal; the qualifier nodes keep `description`.
    const char* nodeDescription = nullptr;
    // Names a node already declared (not a qualifier node; before this tree, or by an earlier spec
    // of this tree in depth-first order) instead of the derived one; then that node is the spec's, none is
    // declared for it, and defaultGranted is unused (the declared node's default is what a check
    // is given). `/r` names `multivoid.msg`.
    std::string nodeOf;
    // A second node, declared before this tree, whose holder may run the command as well; the handler asks which of the
    // two the line it was given needs (command_dispatcher's Holds). Empty: none.
    std::string alsoNode;
    // A handler's arguments, in order; on a targeted parent (Targeted) its one argument, the target
    // its sub-verbs act on.
    std::vector<ArgSpec> args;
    // The reply's verb (`kicked`, `banned`, `teleported`): Register requires it for a spec with a
    // notHost argument or an Exempt qualifier.
    std::string pastTense;
    // Each qualifier's node is declared with the spec, except a Notify one carrying its own `node`
    // (it declares none); a second spec naming the same node (through nodeOf) does not declare it
    // again; one of another kind is refused.
    std::vector<Qualifier> qualifiers;
    Handler handler = nullptr;
    // A spec with sub-verbs may also have its own handler. Without one, its words are the verbs a
    // line continues with, its argument, if any, is read between its name and its sub-verb, and it
    // declares no node (its sub-verbs derive theirs from its path).
    std::vector<CommandSpec> subVerbs;

    // A targeted parent: no handler, one argument taken between its name and its sub-verb,
    // `/mv user <who> permission`. Its argument is the first of each leaf's effective arguments
    // (Registry::ArgsOf), so the leaf's qualifiers judge it. Register requires that argument to be
    // one required Word, Player or PlayerOrId, and refuses an alias on a targeted parent and a
    // qualifier on any spec without a handler. A leaf's argument rules (a Rest last, no required argument after an
    // optional one, a notHost argument needs a pastTense) and its qualifiers' target rules are
    // judged over that effective list.
    bool Targeted() const { return handler == nullptr && !args.empty(); }
};

struct NodeDecl {
    std::string node;
    bool defaultGranted;
    std::string description;
};

class Registry {
public:
    // Refuses (and says why) a tree that breaks a rule, checking all of it before taking any: a name
    // or alias not 1..32 of [a-z0-9]; an alias on a sub-verb, or whose first preset word names no
    // sub-verb of a root that has them; a nodeOf that is not declared, or names a qualifier node; a
    // derived node already declared; a root name or alias already taken, an alias named twice on one
    // root or named as its root; two sub-verbs of one name under a parent; a root named printer,
    // content, admin, command or dev; a Rest argument not last; a required argument after an
    // optional one; a spec with neither handler nor sub-verbs; a spec with a notHost argument or an
    // Exempt qualifier and no pastTense; a notHost Player or PlayerOrId argument on a spec with no Exempt
    // qualifier; a qualifier name not 1..32 of [a-z0-9]; two qualifiers of one kind or name; a
    // GateOffline or Exempt qualifier on a spec whose target arguments are not exactly one Player or
    // PlayerOrId; a GateOffline qualifier whose target is not a PlayerOrId; a PlayerOrId argument with no GateOffline qualifier; a qualifier node already declared as a
    // non-qualifier node or by a qualifier of another kind; a node on a qualifier that is not
    // Notify, or a Notify node DeclareNode did not declare. On success every spec WITH a handler
    // and no nodeOf declares its node, and every qualifier node `<node>.<name>` not declared yet
    // (default false, "<the spec's description> -- <name>"), but for a Notify with its own node.
    bool Register(CommandSpec spec, std::string* why);

    // Adds a node that is not a command (`multivoid.command.selector`); refuses one declared. Only a
    // node added here may be named by a Notify qualifier's `node`.
    bool DeclareNode(NodeDecl d, std::string* why);

    // ASCII case-insensitive over root names and aliases; *alias is the alias that matched, or
    // null when the root's own name did.
    const CommandSpec* FindRoot(std::string_view word, const Alias** alias) const;

    // Every spec with a handler, depth-first: roots by name, sub-verbs in registration order.
    std::vector<const CommandSpec*> AllVerbs() const;

    // Read-only access to registered root specs (for completion snapshot building).
    const std::vector<std::unique_ptr<CommandSpec>>& Roots() const { return roots_; }

    const NodeDecl* FindNode(std::string_view node) const;

    // Calls `fn` for every declared node (commands', qualifiers' and DeclareNode's) in name order.
    // The registry must not change inside `fn`.
    void ForEachNode(const std::function<void(const NodeDecl&)>& fn) const;

    // Read from the table filled at registration (a sub-verb has no parent link of its own); a
    // spec without a handler answers the node its sub-verbs derive from, which no one declared;
    // empty for a spec this registry does not own.
    std::string NodeOf(const CommandSpec& c) const;
    std::string PathOf(const CommandSpec& c) const;  // the words from the root: `time set`

    // The arguments a spec's line carries: for each targeted ancestor from the root down, its one
    // argument, then the spec's own in order. Every per-argument vector of a Context is indexed
    // over this list. Empty for a spec this registry does not own; the pointers are into the
    // owned tree.
    std::vector<const ArgSpec*> ArgsOf(const CommandSpec& c) const;

    // `/` + PathOf with each targeted ancestor followed by ` <its argument>` (`/mv user <who>
    // permission set`), then ` <name>` or ` [name]` per OWN argument (`<name...>` / `[name...]`
    // for Rest and Contexts), then the sub-verbs joined by `|`: in `<...>` when the spec has no
    // handler of its own (`/mv user <who> <permission|parent>`), in `[...]` when it has one
    // (`/time [set|add]`).
    std::string Usage(const CommandSpec& c) const;

private:
    struct SpecInfo {
        std::string path;
        std::string node;
        std::string usageHead;               // `/` + the path, a targeted ancestor's ` <name>` inline
        std::vector<const ArgSpec*> args;    // what ArgsOf returns
    };

    void Record(const CommandSpec& c, const std::string& parentPath, const std::string& parentNode,
                const std::string& parentUsage, const std::vector<const ArgSpec*>& inherited);

    std::vector<std::unique_ptr<CommandSpec>> roots_;  // never moved or changed after Register
    std::map<std::string, NodeDecl, std::less<>> nodes_;
    std::map<std::string, QualKind> qualifierNodes_;  // the nodes of nodes_ a qualifier declared
    std::set<std::string, std::less<>> plainNodes_;   // the nodes of nodes_ DeclareNode declared
    std::unordered_map<const CommandSpec*, SpecInfo> info_;
};

}  // namespace coop::commands

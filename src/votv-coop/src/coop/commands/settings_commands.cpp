// coop/commands/settings_commands.cpp -- see coop/commands/settings_commands.h.
//
// A credential is answered before the lookup: a value typed into a command line travels, is
// echoed in the reply and stays in the chat history, which a password must not. Every other word
// that names no server-scope row is answered "No server setting is named <word>.".

#include "coop/commands/settings_commands.h"

#include "coop/commands/action_source.h"
#include "coop/commands/command_dispatcher.h"
#include "coop/permissions/explicit_only.h"
#include "coop/permissions/rights_lines.h"

#include <string>
#include <utility>

namespace coop::commands::settings {
namespace {

using config::SetResult;

std::string NotChangedHere(const char* key) {
    return std::string(key) + " holds a credential; it is not set by a command.";
}

// The node a caller who is not the operator needs for a rule of the game (a row declared Server): the cheats' own for a
// row that opens or closes them, else /set's. Null for the host's own settings, which are the operator's alone.
const char* RightNodeFor(const config_registry::Row* row) {
    config_registry::RowScope scope{};
    if (!config_registry::ScopeOf(row, scope) || scope != config_registry::RowScope::Server) return nullptr;
    return (config_registry::RowFlags(row) & config_registry::kRowGrantsCheats) != 0
               ? coop::permissions::kCheatsSwitchNode
               : "multivoid.set";
}

// The row the first argument names, when this caller may change it; else null with the reply already made.
const config_registry::Row* NamedRow(const Ports& p, Context& ctx) {
    const std::string& word = ctx.texts[0];
    if (const char* credential = p.credentialKey(word)) {
        ctx.Reply(NotChangedHere(credential));
        return nullptr;
    }
    const config_registry::Row* row = p.findServerRow(word);
    if (row == nullptr) {
        ctx.Reply("No server setting is named " + word + ".");
        return nullptr;
    }
    if (ctx.caller.isOperator) return row;
    const char* const node = RightNodeFor(row);
    if (node == nullptr) {
        ctx.Reply("Only the host can change " + std::string(row->key) + ".");
        return nullptr;
    }
    if (!Holds(ctx, node)) {
        const coop::permissions::rights::Line* right = coop::permissions::rights::OfNode(node);
        ctx.Reply(NotGiven(right ? std::string(right->phrase) : std::string(row->key)));
        return nullptr;
    }
    return row;
}

// Records a setting the verb changed: the row's key and label as the target, the command line as
// the description. Called only when the row's text differs before and after.
void Record(const Ports& p, const Context& ctx, const config_registry::Row* row, const std::string& description) {
    if (!p.log) return;
    coop::permissions::Action a;
    FillSource(ctx, a);
    a.targetType = "setting";
    a.targetId = row->key;
    const char* label = config_registry::RowLabel(row);
    a.targetName = label ? label : row->key;
    a.description = description;
    p.log(a);
}

// The value as the row reads it, which is what is kept, sent and printed: no byte a caller typed past a typed row's
// value reaches the file, the wire or a log. A string row's bytes are its value.
std::string Parsed(const config_registry::Row* row, const std::string& text) {
    return config::ResolvedText(*row, text);
}

// A guest's slot, under whose name his change is announced.
uint8_t By(const Context& ctx) { return ctx.caller.slot > 0 ? static_cast<uint8_t>(ctx.caller.slot) : 0; }

// The operator writes his file; any other caller changes this game's value alone.
Handler SetHandler(const Ports& p) {
    return [p](Context& ctx) {
        const config_registry::Row* row = NamedRow(p, ctx);
        if (row == nullptr) return;
        std::string why;
        if (!p.valid(row, ctx.texts[1], &why)) { ctx.Reply(std::string(row->key) + ": " + why); return; }
        const std::string value = Parsed(row, ctx.texts[1]);
        const std::string before = Parsed(row, p.current(row));
        const bool op = ctx.caller.isOperator;
        // A guest's value equal to the one in force changes nothing. The operator's changes nothing only where his own file
        // gives it too; otherwise it is written, and a value a guest set for this game alone ends with it.
        if (value == before && (!op || value == Parsed(row, p.own(row)))) {
            ctx.Reply(std::string(row->key) + " is now " + value + ".");
            return;
        }
        const SetResult result = op ? p.set(row, value.c_str()) : p.setForSession(row, value.c_str(), By(ctx));
        if (result == SetResult::Refused) { ctx.Reply(std::string(row->key) + " was not changed."); return; }
        const std::string after = Parsed(row, p.current(row));
        // A guest who changed a rule reads the line everybody reads, so he gets no reply of his own.
        if (op)
            ctx.Reply(std::string(row->key) + " is now " + after +
                      (result == SetResult::HeldNotSaved ? " for this game; the settings file could not be written." : "."));
        if (after != before) Record(p, ctx, row, "/set " + std::string(row->key) + " " + after);
    };
}

// The operator takes his line out of the file; any other caller takes this game's value back to what that file gives.
Handler ResetHandler(const Ports& p) {
    return [p](Context& ctx) {
        const config_registry::Row* row = NamedRow(p, ctx);
        if (row == nullptr) return;
        const std::string before = Parsed(row, p.current(row));
        const bool op = ctx.caller.isOperator;
        if (!op && before == Parsed(row, p.own(row))) {
            ctx.Reply(std::string(row->key) + " is back to " + before + ".");
            return;
        }
        const SetResult result = op ? p.reset(row) : p.resetForSession(row, By(ctx));
        if (result == SetResult::Refused) { ctx.Reply(std::string(row->key) + " was not changed."); return; }
        const std::string after = Parsed(row, p.current(row));
        if (op && result == SetResult::HeldNotSaved)
            ctx.Reply(std::string(row->key) +
                      " could not be reset: the settings file could not be written, so its stored value still answers.");
        else if (op)
            ctx.Reply(std::string(row->key) + " is back to " + after + ".");
        if (after != before) Record(p, ctx, row, "/reset " + std::string(row->key));
    };
}

CommandSpec SetSpec(const Ports& p) {
    CommandSpec c;
    c.name = "set";
    c.description = "Changes a server setting.";
    c.alsoNode = coop::permissions::kCheatsSwitchNode;
    c.args = {{"setting", ArgKind::Word, false}, {"value", ArgKind::Rest, false}};
    c.handler = SetHandler(p);
    return c;
}

// /reset shares /set's nodes, so a grant of either covers both verbs.
CommandSpec ResetSpec(const Ports& p) {
    CommandSpec c;
    c.name = "reset";
    c.description = "Puts a server setting back to its default.";
    c.nodeOf = "multivoid.set";
    c.alsoNode = coop::permissions::kCheatsSwitchNode;
    c.args = {{"setting", ArgKind::Word, false}};
    c.handler = ResetHandler(p);
    return c;
}

}  // namespace

bool Register(Registry& reg, const Ports& p) {
    return reg.Register(SetSpec(p), nullptr) && reg.Register(ResetSpec(p), nullptr);
}

}  // namespace coop::commands::settings

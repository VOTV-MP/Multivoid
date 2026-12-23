// coop/permissions/rights_view.cpp -- see coop/permissions/rights_view.h.

#include "coop/permissions/rights_view.h"

#include "coop/permissions/resolution.h"

namespace coop::permissions::rights_view {
namespace {

// The entry `rights <line>` writes, as the player's holder has it now.
grants::OwnAnswer OwnOf(const Holder* user, const char* node) {
    if (user != nullptr)
        for (const Node& n : user->nodes.Nodes())
            if (n.key == node && n.expiry == 0 && n.contexts.Empty())
                return n.value ? grants::OwnAnswer::Allowed : grants::OwnAnswer::Denied;
    return grants::OwnAnswer::Unset;
}

bool Answer(Checker& checker, std::string_view id, const ContextSet& subject, int64_t now, const rights::Line& line) {
    const Decision d = Evaluate(*checker.Get(id, subject, now), line.node, false);
    return d.value == Tristate::Undefined ? line.usual == rights::Usual::Yes : d.value == Tristate::True;
}

// A reply line that is neither the edit's "Done:" or "No change." nor the "Rights of" summary.
bool IsOtherReply(std::string_view line) {
    return !line.starts_with("Done:") && line != "No change." && !line.starts_with("Rights of");
}

}  // namespace

Lines Read(const Model& model, std::string_view id, const ContextSet& subject, int64_t now) {
    Lines out{};
    // The answers without the player's own entries come from a copy with those entries taken out; no line's entry
    // answers another line's node, so one copy serves them all.
    Model bare = model;
    const Holder* const user = model.FindUser(id);
    for (size_t i = 0; i < out.size(); ++i) {
        const rights::Line& line = rights::kLines[i];
        if (!line.phrase) continue;
        out[i].own = OwnOf(user, line.node);
        if (out[i].own != grants::OwnAnswer::Unset)
            bare.UnsetNode(HolderKind::User, id, Node{line.node, out[i].own == grants::OwnAnswer::Allowed, 0, {}});
    }
    Checker live(model), without(bare);
    for (size_t i = 0; i < out.size(); ++i) {
        const rights::Line& line = rights::kLines[i];
        if (!line.phrase) continue;
        out[i].inForce = Answer(live, id, subject, now, line);
        out[i].without = Answer(without, id, subject, now, line);
    }
    return out;
}

const char* PressWord(bool inForce, bool without) {
    const bool want = !inForce;
    if (without == want) return "default";
    return want ? "yes" : "no";
}

std::string_view OtherReply(const std::vector<std::string>& replies) {
    for (auto it = replies.rbegin(); it != replies.rend(); ++it)
        if (IsOtherReply(*it)) return *it;
    return {};
}

std::string OtherReplies(const std::vector<std::string>& replies) {
    std::string out;
    for (const std::string& line : replies) {
        if (!IsOtherReply(line)) continue;
        if (!out.empty()) out += '\n';
        out += line;
    }
    return out;
}

}  // namespace coop::permissions::rights_view

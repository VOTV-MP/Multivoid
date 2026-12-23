// coop/commands/command_complete.h -- Minecraft-style command autocomplete and syntax hints.
//
// Engine-free (no ue_wrap include). Builds an immutable CompletionCatalog snapshot from a
// Registry on the game thread, which the render thread queries safely without touching
// game-thread state.

#pragma once

#include "coop/commands/command_registry.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace coop::commands {

struct CompletionNode {
    std::string name;
    std::string description;
    std::string usage;
    std::vector<Alias> aliases;
    std::vector<ArgSpec> args;
    std::vector<CompletionNode> subVerbs;
    bool hasHandler = false;
    bool targeted = false;
};

struct SettingHint {
    std::string key;
    std::string desc;
    std::vector<std::string> valueChoices;  // "true"/"false" for flags, enum tokens for enums
};

struct CompletionCatalog {
    std::vector<CompletionNode> roots;
    std::vector<SettingHint> settings;  // server-scope, non-credential rows sorted by key
};

// A player completion may offer. An `away` one holds no seat: a muted player who left, offered to a Muted
// argument alone, by the nick on the record or by `shortId` when the record has none.
struct PlayerHint {
    std::string nick;
    unsigned short playerNo = 0;
    bool muted = false;
    bool away = false;
    std::string shortId;  // the first eight characters of the id, of an `away` one
};

struct CompletionCandidate {
    std::string insertText;   // exact text to substitute (auto-quoted if it contains spaces)
    std::string displayText;  // shown in the popup list
    std::string hint;         // dim description or #playerNo
    bool appendSpace = false; // whether accepting this single match advances to the next token
};

struct CompletionResult {
    size_t replaceFrom = 0;   // byte offset inside `afterSlash`
    size_t replaceLen = 0;    // byte length inside `afterSlash`
    std::string usageLine;    // e.g. "/kick <player> [reason...]"
    std::string usageDesc;    // command/verb description
    std::vector<CompletionCandidate> candidates;
    bool mutedWord = false;   // the word is a Muted argument, which alone may name an away player
};

// Build an immutable snapshot from `reg` and the server config registry. Safe to hand to the
// render thread.
std::shared_ptr<const CompletionCatalog> BuildCompletionCatalog(const Registry& reg);

// Compute completions and syntax hint for `afterSlash` (the text between `/` and the cursor).
// Pure; safe from any thread once `catalog` is built.
CompletionResult CompleteCommandLine(const CompletionCatalog& catalog,
                                     std::string_view afterSlash,
                                     const std::vector<PlayerHint>& players);

}  // namespace coop::commands

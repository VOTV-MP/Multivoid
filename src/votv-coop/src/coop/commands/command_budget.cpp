// coop/commands/command_budget.cpp -- see coop/commands/command_budget.h.

#include "coop/commands/command_budget.h"

#include "coop/commands/command_line.h"
#include "coop/commands/command_registry.h"
#include "coop/config/config_registry.h"

namespace coop::commands {
namespace {

// A burst of three for a typed correction, then two a second. Deliberate divergence: LuckPerms limits per sender with one
// 500 ms window (reference/LuckPerms/common/src/main/java/me/lucko/luckperms/common/command/CommandManager.java:105)
// and MTA's console has no limit (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:2406-2415); the burst is
// ours.
constexpr coop::net::IntentBudget kLines{3.0f, 2.0f};
// One press of Apply sends a /set for each rule he moved; after every rule at once, one line in three seconds.
constexpr float kRulesPerSecond = 1.0f / 3.0f;
bool g_devOneBudget = false;   // game thread, as every Take

}  // namespace

void DevOneBudget(bool on) { g_devOneBudget = on; }

bool SenderBudget::Take(const Registry& reg, std::string_view line, uint64_t nowMs) {
    const ParsedLine parsed = SplitLine(line);
    const Alias* alias = nullptr;
    const CommandSpec* const root = parsed.words.empty() ? nullptr : reg.FindRoot(parsed.words[0], &alias);
    if (root != nullptr && (root->name == "set" || root->name == "reset") && !g_devOneBudget)
        return rules_.Take({static_cast<float>(coop::config_registry::ServerRuleCount()), kRulesPerSecond}, nowMs);
    return lines_.Take(kLines, nowMs);
}

void SenderBudget::Reset() {
    lines_.Reset();
    rules_.Reset();
}

}  // namespace coop::commands

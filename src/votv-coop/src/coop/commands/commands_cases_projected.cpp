// coop/commands/commands_cases_projected.cpp -- the projected grants table against the registry the host builds
// (coop/permissions/grants_core.h): every Command entry's node is declared by a registered command, the builtins
// declare the DevLocal and Right entries and no Command one. Called from RunSelftest.

#include "coop/commands/command_dispatcher.h"
#include "coop/commands/command_registry.h"
#include "coop/commands/commands_selftest.h"
#include "coop/commands/moderation_commands.h"
#include "coop/commands/mute_commands.h"
#include "coop/commands/settings_commands.h"
#include "coop/permissions/grants_core.h"

#include <cstddef>
#include <iterator>
#include <string>

namespace coop::commands {
namespace {

namespace grants = coop::permissions::grants;

// The first Command entry of `table` whose node no registered command declares; nullptr when every one is.
// A Command entry's node belongs to its command, so an entry nobody declares projects a bit for nothing.
const char* UndeclaredCommandNode(const Registry& reg, const grants::Entry* table, size_t count) {
    for (size_t i = 0; i < count; ++i)
        if (table[i].origin == grants::Origin::Command && reg.FindNode(table[i].node) == nullptr)
            return table[i].node;
    return nullptr;
}

}  // namespace

// The projected table against the registry the host builds: the builtins first, then the moderation, mute and settings
// commands, which derive the nodes the table names. The ports are empty: nothing runs a handler.
void ProjectedCases(Checker& check) {
    Registry reg;
    check(RegisterBuiltins(reg) && moderation::Register(reg, moderation::Ports{}) &&
              mute::Register(reg, mute::Ports{}) && settings::Register(reg, settings::Ports{}),
          "projected: the builtins and the moderation, mute and settings commands register together");
    check(UndeclaredCommandNode(reg, grants::kProjected, static_cast<size_t>(grants::Projected::Count)) == nullptr,
          "projected: every Command entry's node is declared by a registered command");

    bool declaredByTable = true, ownedByCommand = true;
    Registry builtinsOnly;
    RegisterBuiltins(builtinsOnly);
    for (const grants::Entry& e : grants::kProjected) {
        const bool declared = builtinsOnly.FindNode(e.node) != nullptr;
        if (e.origin == grants::Origin::Command) ownedByCommand = ownedByCommand && !declared;
        else declaredByTable = declaredByTable && declared;
    }
    check(declaredByTable, "projected: the builtins declare each DevLocal and Right entry's node");
    check(ownedByCommand, "projected: the builtins declare no Command entry's node");

    // The red: a fixture table naming a node no command declares must be reported, by name.
    const grants::Entry fixture[] = {
        {"multivoid.kick", nullptr, false, grants::Origin::Command},
        {"multivoid.nobody.declares.this", nullptr, false, grants::Origin::Command},
        {"multivoid.dev.local.hud", "A declared dev node.", false, grants::Origin::DevLocal},
    };
    const char* missing = UndeclaredCommandNode(reg, fixture, std::size(fixture));
    check(missing != nullptr && std::string(missing) == "multivoid.nobody.declares.this",
          "projected: a Command entry no command declares is reported");
}

}  // namespace coop::commands

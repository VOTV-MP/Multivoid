// coop/permissions/grants_core.cpp -- see coop/permissions/grants_core.h.

#include "coop/permissions/grants_core.h"

#include "coop/permissions/explicit_only.h"
#include "coop/permissions/gameplay_nodes.h"

namespace coop::permissions::grants {

const Entry kProjected[static_cast<size_t>(Projected::Count)] = {
    {"multivoid.dev.local.freecam", "The free camera (without its teleport).", false, Origin::DevLocal},
    {"multivoid.dev.local.hud", "The position readout.", false, Origin::DevLocal},
    {"multivoid.dev.local.overlay", "Labels over objects.", false, Origin::DevLocal},
    // A product right, not a developer tool: it sits under the dev.local prefix because that prefix names this table,
    // the rights the host projects to a machine as one bit each. It has no registered default: unset for a player, the
    // host's net.allow_player_cheats decides (DecideCheatRights), and the bit carries the final answer.
    {"multivoid.dev.local.cheats", "Use the Sandbox menu and the cheat tools; unset, the server setting decides.", false,
     Origin::Right},
    // The moderation actions, these four and the mute below: each node is declared by its command
    // (coop/commands/moderation_commands, mute_commands), which holds its default and description; the bit tells a
    // client's UI whether to offer the action.
    {"multivoid.tp", nullptr, false, Origin::Command},
    {"multivoid.tphere", nullptr, false, Origin::Command},
    {"multivoid.kick", nullptr, false, Origin::Command},
    {"multivoid.ban", nullptr, false, Origin::Command},
    // The Sandbox menu's bit, of the cheats node above: one answer of the host's covers both.
    {"multivoid.dev.local.cheats", nullptr, false, Origin::SharedNode},
    // The mute, after the others: the table is in wire order, and it grows at its end.
    {"multivoid.mute", nullptr, false, Origin::Command},
    // A player's right, granted unless the host denies it: their own Settings say why the choice does not work.
    {"multivoid.plate.hide", "Hide the own nameplate from other players.", true, Origin::Right},
    // The crematorium, a moderation action as the four above.
    {"multivoid.cremate", nullptr, false, Origin::Command},
    // What a player may do in the shared world, which the host's gameplay checks answer by (gameplay_nodes).
    {gameplay_nodes::kPrinterUse.node, nullptr, gameplay_nodes::kPrinterUse.defaultGranted, Origin::Gameplay},
    {gameplay_nodes::kToolgunRemove.node, nullptr, gameplay_nodes::kToolgunRemove.defaultGranted, Origin::Gameplay},
    {gameplay_nodes::kToolgunPropProps.node, nullptr, gameplay_nodes::kToolgunPropProps.defaultGranted,
     Origin::Gameplay},
    // The two rights to change the game's rules: /set's own node, and the one that opens its cheat rows.
    {"multivoid.set", nullptr, false, Origin::Command},
    {kCheatsSwitchNode, "Turn cheats on and off, and choose who may use them. A wildcard does not give it.", false,
     Origin::Right},
    // The strike with lightning, a cheat command's own node: the cheats right does not give it.
    {"multivoid.lightning", nullptr, false, Origin::Command},
};

CheatRow CheatRowOfToken(std::string_view token) {
    if (token == "yes") return CheatRow::Yes;
    if (token == "by_mode") return CheatRow::ByMode;
    return CheatRow::No;
}

// Source has the server's switch alone (sv_cheats, reference/source-sdk-2013/src/game/server/client.cpp:1167); MTA
// answers a player's own grant over a default (reference/mtasa-blue/Server/mods/deathmatch/logic/
// CAccessControlListManager.cpp:363-392). Ours is a switch with a per-player answer over it, and a default that follows
// the world's mode, as single player gives the Sandbox menu in Sandbox alone.
CheatRights DecideCheatRights(bool on, bool owner, OwnAnswer own, CheatRow row, bool sandboxWorld) {
    CheatRights r;
    if (owner || own == OwnAnswer::Allowed) {
        r = {true, true};
    } else if (own == OwnAnswer::Unset) {
        const bool yes = row == CheatRow::Yes;
        r = {yes || (row == CheatRow::ByMode && sandboxWorld), yes};
    }
    if (!on) r = {r.sandboxMenu && sandboxWorld, false};
    return r;
}

uint64_t Pack(uint32_t serial, uint32_t bits) {
    return (static_cast<uint64_t>(serial) << 32) | bits;
}

bool ReadBit(uint64_t packed, uint32_t currentSerial, bool isHost, Projected n) {
    if (static_cast<uint32_t>(packed >> 32) != currentSerial) return isHost;
    return ((static_cast<uint32_t>(packed) >> static_cast<uint32_t>(n)) & 1u) != 0;
}

bool Due(const DueState& last, uint64_t revision, uint32_t serial, int64_t nowSeconds) {
    return revision != last.revision || serial != last.serial ||
           (last.earliest != 0 && nowSeconds > last.earliest);
}

int64_t MergeEarliest(int64_t a, int64_t b) {
    if (a == 0) return b;
    if (b == 0) return a;
    return a < b ? a : b;
}

}  // namespace coop::permissions::grants

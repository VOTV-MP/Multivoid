// coop/cheats/cheat_rights.h -- who may use the Sandbox menu and the cheat tools: the host's answer for each player.
// net.cheats is asked first (coop/cheats/world_cheats): off, nobody has the tools. Then the host's setting
// net.allow_player_cheats is the rule for a player it has said nothing about, and the player's own
// permission entry multivoid.dev.local.cheats is what it said about one (coop/permissions/grants_core holds the
// table). The host alone computes this: a client is sent the two answers as bits of its grants word and reads those
// (coop/session/local_grants), never the setting. Game thread, on the host.

#pragma once

#include "coop/permissions/grants_core.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace coop::net { class Session; }

namespace coop::cheats::rights {

// The teleport and the free camera come with the cheats: for a player who holds them they are what a player the host
// said nothing about them has of the two nodes, so an explicit answer on either node still wins. `cheats` is the
// player's cheat right and `declared` the node's declared default, which every other node keeps. Pure.
inline bool DefaultUnderCheats(std::string_view node, bool cheats, bool declared) {
    using coop::permissions::grants::kProjected;
    using coop::permissions::grants::Projected;
    return node == kProjected[static_cast<size_t>(Projected::Tp)].node ||
                   node == kProjected[static_cast<size_t>(Projected::Freecam)].node
               ? cheats
               : declared;
}

// DefaultUnderCheats for the player `id`, who is not the host: the default a check of `node` is given. Asked only for
// the two nodes, so a check of another reads no rights.
bool DefaultFor(std::string_view node, const std::string& id, bool declared);

// Cache the session, for the Players page's reads and the senders' checks. Once, at boot.
void Install(coop::net::Session* session);

// What the host's page shows about one player.
struct PlayerRight {
    // The host's own entry on him, which the page writes: the node on that player's own holder, bound to no context.
    coop::permissions::grants::OwnAnswer entry = coop::permissions::grants::OwnAnswer::Unset;
    coop::permissions::grants::CheatRights ofEntry;   // what that entry and the host's setting alone would give
    // What he holds now, as the grants bits carry it: groups, wildcards, bound and temporary entries included.
    coop::permissions::grants::CheatRights inForce;
};

// The page's answer about the player `id`, seated or gone. False where this machine hosts no session, and for an
// empty id.
bool ReadPlayerRight(const std::string& id, PlayerRight& out);

// The rights of the player `id`; `owner` is true for the host's own id alone, which has both. An empty id that is not
// the owner's has neither.
coop::permissions::grants::CheatRights RightsOfId(const std::string& id, bool owner);

// Whether the sender in `slot` (1..) may ask the host for a cheat, and whether it may ask for what the Sandbox menu
// makes: its rights, proved by its id.
bool SenderMayCheat(const coop::net::Session& s, uint8_t slot);
bool SenderMayUseMenu(const coop::net::Session& s, uint8_t slot);

// Each pass of the host's grants tick: true when an answer may differ from the last pass for a reason the permission
// model's revision does not carry, which is net.cheats, the host's setting or the running world's mode. It reads the mode.
bool Moved();

// How many of those passes answered true: a shown page compares it beside the model's revision.
uint32_t Moves();

}  // namespace coop::cheats::rights

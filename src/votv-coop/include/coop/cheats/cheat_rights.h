// coop/cheats/cheat_rights.h -- who may use the Sandbox menu and the cheat tools: the host's answer for each player.
// The host's setting net.allow_player_cheats is the rule for a player it has said nothing about, and the player's own
// permission entry multivoid.dev.local.cheats is what it said about one (coop/permissions/grants_core holds the
// table). The host alone computes this: a client is sent the two answers as bits of its grants word and reads those
// (coop/session/local_grants), never the setting. Game thread, on the host.

#pragma once

#include "coop/permissions/grants_core.h"

#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::cheats::rights {

// Cache the session; the Players page asks by slot. Once, at boot.
void Install(coop::net::Session* session);

// The host's own entry about the player in `slot` (1..), as his page shows and writes it: the node on that player's own
// holder, not what a group or a wildcard gives him. False where this machine hosts no session, and for a player with no
// proved id.
bool ReadPlayerEntry(int slot, coop::permissions::grants::OwnAnswer& out);

// The rights of the player `id`; `owner` is true for the host's own id alone, which has both. An empty id that is not
// the owner's has neither.
coop::permissions::grants::CheatRights RightsOfId(const std::string& id, bool owner);

// Whether the sender in `slot` (1..) may ask the host for a cheat, and whether it may ask for what the Sandbox menu
// makes: its rights, proved by its id.
bool SenderMayCheat(const coop::net::Session& s, uint8_t slot);
bool SenderMayUseMenu(const coop::net::Session& s, uint8_t slot);

// Each pass of the host's grants tick: true when an answer may differ from the last pass for a reason the permission
// model's revision does not carry, which is the host's setting or the running world's mode. It reads the mode.
bool Moved();

}  // namespace coop::cheats::rights

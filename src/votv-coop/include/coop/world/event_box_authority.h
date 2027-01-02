// coop/world/event_box_authority.h -- an event box whose walk-in makes what every peer shares fires on the host alone.
//
// A story event's trigger_box_N_C runs its targets when a player of its class list walks in. The host's own copy sees a
// client's puppet, a mainPlayer_C, as it sees its own player, so a client's walk-in already runs the host's box and
// what it makes reaches every peer. A client's copy of a box can be armed too, by a replayed row or the save it joined
// with, and its walk-in ran the client's copy as well: the dropped Ariral gun (TB_event_arirToe) then stood on that
// client twice, the host's and its own. The Ariral ship's box (TB_event_arirAppear) and the obelisk's (TB_event_obelisk)
// bring what a guest gets from the host (coop/world/event_show_sync, obelisk_sync); a guest that joined before the host
// walked in kept its own box armed, and a second obelisk fell for it later. CLIENT: a listed box's overlap is refused.
//
// The teleport chamber's box runs on every machine that sees a player walk in, and its trigger (trigger_tpChamberSpawn_C)
// shows each player the flash, the shake and the power going down, then makes the chamber with its gravity gun. CLIENT: the
// trigger runs its show and the one spawn, the chamber's, is refused: the host's chamber and gun come as any prop. Game thread.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::event_box_authority {

void Install(coop::net::Session* session);

void OnDisconnect();

// [dev] The chambers this client's trigger was refused this process, for the chamber drill. Game thread.
uint32_t DevChamberRefusals();

}  // namespace coop::event_box_authority

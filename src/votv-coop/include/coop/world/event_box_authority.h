// coop/world/event_box_authority.h -- an event box whose walk-in makes shared props fires on the host alone.
//
// A story event's trigger_box_N_C runs its targets when a player of its class list walks in. The host's own copy sees a
// client's puppet, a mainPlayer_C, as it sees its own player, so a client's walk-in already runs the host's box and
// what it makes reaches every peer. A box whose row is replayed on clients was armed on the client too, and its walk-in
// ran the client's copy as well: the dropped Ariral gun (TB_event_arirToe) then stood on that client twice, the host's
// and its own. CLIENT: the overlap of each listed box is refused, so only the host's box runs.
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

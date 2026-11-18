// coop/building/building_inert.h -- a client cannot change a wall or poster on its own.
//
// The host decides what a wall or poster is, and every client copy is a record of it (building_apply). On a client during a
// session, the Blueprint bodies that would change a piece are cancelled at the script gate, before they run: the wall's
// damage, its fix (which leaves `isFine` true, so a wallfixer spends nothing), the wet wall's drying tick, the unfinished
// wall's brick overlap and its buildWall, and the poster's take and change actions. building_apply's own calls pass.
// The calls the lane does not cover are a stated limit until the client's own acts are sent to the host: the wallbuilder's
// dismantle, the cheat wallfixer's direct health write, and a wall or poster the client's own tool places, which the host
// never learns of and which these rows leave as inert as the rest.
// MTA lets a client predict a change and corrects it by the server's word
// (reference/mtasa-blue/Client/mods/deathmatch/logic/CPacketHandler.cpp:2723); the game's own body would diverge here, so
// it is cancelled. Game thread.

#pragma once

namespace coop::building_inert {

// Per tick: the rows are registered and settled. A latched read once they have.
void TickWatches();

}  // namespace coop::building_inert

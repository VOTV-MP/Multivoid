// coop/session/join_placement.h -- where a client's own body is put in the world it joins.
//
// A body that appears in the join's world is first left at the KPP gate, the spot the join writes into the save, because
// the world is still being made under it: the bed is a prop the load has not spawned yet, and a lake's ice turns solid
// only when the game's season update has run, so a player put there early falls through it. The place is therefore owed at
// the appearance and paid on the tick this client announces its world ready, before its pose streams: no peer sees the
// gate. Game thread only.

#pragma once

namespace coop::join_placement {

// A new local body stands in the world: takes the join's answer (player_inventory_sync::TakeJoinPlacement) and owes it.
// A returning player's first body is owed the spot their profile names; every other body, a respawn included, the start
// point: the KPP gate in a fresh game (day 0 to 2), after that the floor beside the base's bed (coop/player/shelter_spot).
void Owe();

// Each tick with a live local body `pawn`: pays what is owed once that body's world is the announced one. Cheap when
// nothing is owed.
void PayWhenReady(void* pawn);

// True from Owe until the payment: the body does not stand where its player does, so its place is nobody's to record.
bool Owed();

// The session or its announce ended: nothing is owed any more.
void Forget();

}  // namespace coop::join_placement

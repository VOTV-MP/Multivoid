// coop/building/building_birth.h -- the host tells its clients of the walls and posters it builds, changes and loses.
//
// A wall or poster is born through the spawn's finish, which the spawn watcher hands this lane (host_spawn_watcher::
// RegisterFamily) before its prop filter drops it. The finish only queues it: the piece's own body has not run yet, and
// a wall built by the toolgun has its health set after it. At the next drain the piece is enrolled (a Building row) and a
// birth goes to the clients, carrying its identity and the record it has by then. A record change is announced by a watch
// on the bodies that make one (the wall's damage and fix, the unfinished wall's brick overlap, the poster's picker and its
// change action): the piece joins a dirty set and the drain sends one state per piece. A damage also latches the row's
// DamagedSinceLoad, which every state and birth carries. The end of a piece's play is announced by the death seam: a wall
// or poster row sends a destroy, a nail row and a stream-out send nothing. Ops go out only while a client is ready; with
// none, the owed ones are dropped, since a joiner is told every piece at its connect replay, a state after each piece
// (SendReplayState), as MTA's BroadcastOnlyJoined reaches joined players only
// (reference/mtasa-blue/Server/mods/deathmatch/logic/CPlayerManager.cpp:159-172). A send the transport takes is the
// delivery: no retry. A record past the blob ceiling is not synced, said once. The drain sends a few births and states a
// tick. Game thread.

#pragma once

#include "coop/building/building_state.h"
#include "coop/element/building.h"
#include "coop/element/death_seam.h"

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::building_birth {

// Whether `cls` is one of the seven wall and poster classes (building_state::FamilyName). Game thread.
bool IsWallOrPoster(void* cls);

// Registers the family with the spawn watcher. Idempotent; called once when the lane is installed.
void Install();

// Per tick: the watches on the bodies that change a piece are registered and settled. A latched read once they have.
void TickWatches();

// A piece's actor ended its play (the death seam): a wall or poster row announces it, before its row is released.
void OnPieceEnd(const coop::element::death_seam::Death& death);

// The join: the state of one piece to `slot`, after its `piece` op. False when it did not go.
bool SendReplayState(coop::net::Session& session, int slot, void* actor, const coop::element::Building& row);

// The session ended or the world changed: what is queued goes.
void Clear();

namespace dev {
// Called after each op the lane sent, with whether the transport took it (false too where a drill red skipped the send):
// the building state drill waits on its leg's op.
using SentFn = void (*)(uint8_t op, uint32_t eid, bool sent);
SentFn& SentHook();
// The drill's expected state for `eid`, on the wire kind, host only and only while the drill is on.
bool SendMark(uint32_t eid, const coop::building_state::Mark& mark);
}  // namespace dev

}  // namespace coop::building_birth

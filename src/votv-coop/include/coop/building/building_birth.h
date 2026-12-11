// coop/building/building_birth.h -- the host tells its clients of the walls, posters and nails it builds, changes and loses.
//
// A piece is born through the spawn's finish, which the spawn watcher hands this lane (host_spawn_watcher::
// RegisterFamily) before its prop filter drops it. The finish only queues it: the piece's own body has not run yet, a wall
// built by the toolgun has its health set after it, and a nail's ends are found by the body that follows. At the next
// drain, which runs after the tick's prop births so an end born in that tick has its element id, the piece is enrolled (a
// Building row) and a birth goes to the clients with its identity, its record and, for a nail, its suffix (building_nail).
// A record change is announced by a watch on the bodies that make one (a wall's damage and fix, the unfinished wall's brick
// overlap, a poster's picker and change action, a nail's broken body and addDamage): the piece joins a dirty set and the
// drain sends one state per piece. A damage also latches the row's DamagedSinceLoad. The end of a piece's play is announced
// by the death seam: its row sends a destroy, a stream-out sends nothing. Ops go out only while a client is ready; with
// none, the owed ones are dropped, since a joiner is told every piece at its connect replay, a state after each piece
// (SendReplayState), as MTA's BroadcastOnlyJoined reaches joined players only
// (reference/mtasa-blue/Server/mods/deathmatch/logic/CPlayerManager.cpp:159-172). A send the transport takes is the
// delivery: no retry. A record past the blob ceiling is not synced, said once. Game thread.

#pragma once

#include "coop/building/building_state.h"
#include "coop/element/building.h"
#include "coop/element/death_seam.h"

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::building_birth {

// Whether `cls` is one of the fourteen wall, poster and nail classes (building_state::FamilyName). Game thread.
bool IsFamilyPiece(void* cls);

// HOST: a body that changes `actor`'s record ran: the piece joins the dirty set and the drain sends one state. A no-op
// off the host and for an actor that is no family piece. `damaged` latches the row's DamagedSinceLoad at the drain.
void MarkChanged(void* actor, bool damaged);

// Registers the family with the spawn watcher. Idempotent; called once when the lane is installed.
void Install();

// Per tick: the watches on the bodies that change a piece are registered and settled. A latched read once they have.
void TickWatches();

// A piece's actor ended its play (the death seam): its row announces it, before the row is released.
void OnPieceEnd(const coop::element::death_seam::Death& death);

// The join: the state of one piece to `slot`, after its `piece` op. False when it did not go.
bool SendReplayState(coop::net::Session& session, int slot, void* actor, const coop::element::Building& row);

// The session ended or the world changed: what is queued goes.
void Clear();

namespace dev {
// What became of an op at the lane's send point: sent, refused by the transport (a dying link), not written (its record
// could not be read or encoded, or it is past the transport's ceiling), or skipped by a drill red.
enum class SendOutcome : uint8_t { Sent, Refused, NotWritten, Skipped };
// Called at each op's send point with its outcome (a nail whose end key no client takes is refused before it, by design):
// the building state drill waits on its leg's op.
using SentFn = void (*)(uint8_t op, uint32_t eid, SendOutcome outcome);
SentFn& SentHook();
// The drill's expected state for `eid`, on the wire kind, host only and only while the drill is on.
bool SendMark(uint32_t eid, const coop::building_state::Mark& mark);
// The same for a nail's expected state (op 5).
bool SendNailMark(const coop::building_state::NailMark& mark);
}  // namespace dev

}  // namespace coop::building_birth

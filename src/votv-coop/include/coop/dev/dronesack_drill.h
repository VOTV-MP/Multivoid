// coop/dev/dronesack_drill.h -- [dev] the drone sack measure drill: what happens to what is dropped onto the drone sack, on
// each peer; it changes no product behaviour. Lines are tagged [SACK-DRILL]; a stuck leg says ABANDONED (--dead-marker).
// Both peers run it with the same dronesack_drill value; in arms 1-4 the host puts a prop_dronesack_C in front of itself,
// names it in the lobby chat, and waits for the client to say its mirror is bound.
//   1 -- the host drops a crate 150 cm above the sack; for 15 s each peer logs the crate's local destroy with the caller's
//        class, the client whether its seam sent a PropDestroy, the host whether one reached it.
//   2 -- six loose props on a ring round the sack; the client carries each over it with the director and lets go; once each is
//        filed, destroyed or at rest the host compares the records filed with the props gone: PASS, FAIL or INVALID.
//   3 -- the host drops six cups and a crate onto the sack, then calls the drone; both peers read a census of every world
//        container ([SACK-CENSUS]) at the call, at the sale and 5 s later, and the crate's GObjStack index is logged.
//   4 -- arm 3, the client pressing its first slot at the sale marker: refused Gone, the sack stays 0, its mirror reads 0 in 2 s.
//   5 -- no sack on the floor: the host runs a parked drone's own dropSack and the client's copy must hide its sack mesh as
//        its hasSack reads clear (dronesack_drill_unhook.cpp, `rig: VERDICT dronesack-arm5`). Red: drone_sack_hide_off.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::dronesack_drill {

bool IsEnabled();

// Game thread, once per pump tick; a single bool read when off.
void Tick(coop::net::Session* s);

// The session's end: a rejoin runs the drill again.
void OnDisconnect();

// The hooks of the destroy seam and the PropDestroy receiver; each is a bool read until the drill arms them.
// NoteDestroy: an actor's K2_DestroyActor has returned; `caller` is the object whose script called it (null: native).
void NoteDestroy(void* actor, void* caller);
// NoteBroadcast: the destroy seam sent a PropDestroy for `actor`.
void NoteBroadcast(void* actor);
// NoteWirePropDestroy: an accepted PropDestroy from peer slot `slot`, before the receiver destroys anything.
void NoteWirePropDestroy(uint32_t eid, const char* key, uint8_t keyLen, int slot);

}  // namespace coop::dev::dronesack_drill

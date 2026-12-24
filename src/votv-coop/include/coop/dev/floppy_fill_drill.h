// coop/dev/floppy_fill_drill.h -- [dev] a floppy box that is full when the host's sweep first sees it shows its discs to
// every peer (coop/interactables/floppybox_sync).
// floppy_fill_drill=run on the host and slot 1: the host makes a box beside its player and puts two discs in it in the same
// tick, as a box out of the inventory loads its own; slot 1 reads its copy. The host says `rig: VERDICT floppyfill
// PASS|FAIL|INVALID`: PASS when slot 1's copy holds the same two. A bound only says INVALID. Red: floppybox_fill_off. Dev layer.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::floppy_fill_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::floppy_fill_drill

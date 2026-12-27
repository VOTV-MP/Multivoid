// coop/dev/self_end_drill.h -- [dev] judges the props that end themselves (row self_end_drill, off|run|reds|alone|
// join_armed, every peer): the flare grenade, the lithium, the comet, the landmine and the impostor.
//   run         a host and a guest play each leg; a forged contact is sent too, and a close leg counts the blasts
//   reds        the same session with one half broken per leg (self_end::dev::SetRed); each leg must fail on its line
//   alone       a host with no guest, as in single player
//   join_armed  a third player joins while the guest stands on a mine
// Each leg passes or fails on events and counts: self_end's counts, the ending functions that ran and the blasts they
// made, what stands on each peer and the removals the guest sends. A bound only says INVALID. In run, alone and
// join_armed the first FAIL ends the drill. A startInvinc guard keeps the players alive and every achievement is
// cancelled. One verdict ends it: 'rig: VERDICT self-end PASS|FAIL|INVALID'.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::self_end_drill {

// Cache the session and register the watches. Called from the dev lanes' install every pump tick; idempotent.
// No-op when off.
void Install(coop::net::Session* session);

// Advance this peer's step. Every pump tick in a world. Game thread.
void Tick();

// The session ended: the walk ends, the guard, the red and the calendar are put back, the legs start over.
void OnDisconnect();

}  // namespace coop::dev::self_end_drill

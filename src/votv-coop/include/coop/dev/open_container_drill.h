// coop/dev/open_container_drill.h -- what a bowl, a plate, a basket, a bucket or a fridge shelf holds rides it on every
// machine (coop/interactables/garbage_bin_sync). open_container_drill=run|join on BOTH peers. The host lays one of each
// open container and drops a raw patty into each; once its containers glued them it moves every container by 1 m and, with
// them at rest and their states sent, says their element ids. Slot 1 reads its copies on that line, with none of their
// states left to apply, and says per container whether a patty hangs on it and stands over it. run: the containers are laid
// before slot 1.
// join: they are laid and their patties glued before slot 1 is in. PASS: each patty glued on the host is glued to the
// client's copy too and moved with it, none is glued on the client alone, and a bowl, a plate, a basket and a bucket were
// among them. The host says `rig: VERDICT open_container PASS|FAIL|INVALID`; a bound says INVALID only. Slot 1 says FAIL
// at once when the container's tick body ran on a bucket of its own after its drill started (prop_bucket_C's tick calls it).
// Reds: open_container_off=1 (the witness stands down, and the run fails at the contents) | bucket (the witness). Dev layer.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::open_container_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::open_container_drill

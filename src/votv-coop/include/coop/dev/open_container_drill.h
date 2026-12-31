// coop/dev/open_container_drill.h -- what a bowl, a plate, a basket, a bucket or a fridge shelf holds rides it on every
// machine (coop/interactables/garbage_bin_sync). open_container_drill=run|join on BOTH peers. The host lays one of each
// open container, held, and drops a raw patty into each, one of them 3 m off, teleported in later with nothing streamed.
// Once its containers glued them it moves every container by 1 m and, with them at rest and their states sent, says their
// patties' places and their element ids. Slot 1 reads its copies on that line, with none of their states left to apply,
// and says per container whether a patty hangs on it, stands over it and stands on the host's place. run: laid with slot 1
// in. join: laid and glued before slot 1 is in. PASS: each patty glued on the host is glued to the client's copy too, over
// it and within 10 cm of the host's place in its frame, none is glued on the client alone, and a bowl, a plate, a basket
// and a bucket were among them. The host says `rig: VERDICT open_container PASS|FAIL|INVALID`; a bound says INVALID only.
// Slot 1 says FAIL at once when the container's tick body ran on a bucket of its own (prop_bucket_C's tick calls it).
// Reds: open_container_off=1 (the witness stands down; the contents fail) | bucket (the witness), garbage_bin_place_off
// (the far patty's place). Dev layer.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::open_container_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::open_container_drill

// coop/dev/bucket_fill_drill.h -- [dev] the water of a client's carried bucket, up and down, is one with the host's (`[dev]
// bucket_fill_drill` on both peers; VOTVCOOP_BUCKET_FILL_DRILL; one client).
//
// The HOST sends the client by the game's own teleport to a checked floor by unfrozen water and stands an empty bucket beside
// it. The CLIENT grips its copy by the game's own pick up, holds it upright in the water until the host has answered the rise,
// then rolls it step by step until about half is left, over three answers at least; both times the two copies must read the
// same level, the second lower. The HOST then takes 3 cm while the client carries it, and the client's copy must fall by that
// once, with no blob born of it: `rig: VERDICT bucket_fill PASS`, FAIL at the first step that breaks it, INVALID when a step
// could not be made or a wait ended on no event. Reds (client): bucket_red=pin (a lowering row leaves the drawn level) and
// bucket_red=level (a fall is not asked).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::bucket_fill_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: the steps start afresh.
void OnDisconnect();

}  // namespace coop::dev::bucket_fill_drill

// coop/dev/bucket_fill_drill.h -- [dev] the water of a client's carried bucket, up and down, is one with the host's (`[dev]
// bucket_fill_drill` on both peers; VOTVCOOP_BUCKET_FILL_DRILL; one client).
//
// The HOST sends the client by the game's own teleport to a checked floor by unfrozen water and stands an empty bucket beside
// it. The CLIENT grips its copy by the game's own pick up and holds it upright in the water until the host has answered the
// rise. `on`: it lifts the bucket out and rolls it step by step until about half is left, over three answers at least, both copies read the
// same level and the host has spawned the pour's blobs and refused none; the HOST then takes 3 cm, and the client's copy
// must fall by that once, with no blob born of it. `pour`: lifted out, it pours the bucket out without stopping, each ask for a fall held
// until six blobs have gone; the host must take blobs ahead of their fall and refuse none. `rig: VERDICT bucket_fill`,
// INVALID when a step could not be made or a wait ended on no event. Reds: bucket_red=pin (the client: a lowering row leaves
// the drawn level), level (the client: a fall is not asked) and debt (the host: no blob ahead of its fall).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::bucket_fill_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: the steps start afresh.
void OnDisconnect();

}  // namespace coop::dev::bucket_fill_drill

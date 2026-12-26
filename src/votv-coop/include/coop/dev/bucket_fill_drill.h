// coop/dev/bucket_fill_drill.h -- [dev] water a client's carried bucket takes from standing water is the host's (`[dev]
// bucket_fill_drill` on both peers; VOTVCOOP_BUCKET_FILL_DRILL; one client).
//
// The HOST stands an empty bucket before its player and names it, with the unfrozen water nearest to it, to the client. The CLIENT
// grips its copy by the game's own pick up, holds it upright in that water so its own tick fills it, lifts it out, and says what
// its copy holds by then. The host judges its own copy: `rig: VERDICT bucket_fill PASS` when both keep the water, FAIL when either
// lost it, INVALID when the game never filled the client's copy or a wait ended on no event. Red: bucket_red=fill (client).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::bucket_fill_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: the steps start afresh.
void OnDisconnect();

}  // namespace coop::dev::bucket_fill_drill

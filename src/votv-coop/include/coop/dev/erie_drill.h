// coop/dev/erie_drill.h -- [dev] the living Erie is the host's (`[dev] erie_drill=<arm>`; VOTVCOOP_ERIE_DRILL, on both
// peers). Each arm says `rig: VERDICT erie ...` where it is judged; a bound only says INVALID. Arms and (reds):
//   mirror      -- the client's one Erie is a mirror, and stands through its own fireDamage (erie_rows_off).
//   join, join-drag -- a joiner holds the host's Erie or drag, and none of its own save load's (join: erie_twin_keep).
//   saved       -- the walk names an Erie the birth catch left out (erie_birth_unlisted); joiner holds it (erie_walk_off).
//   guest-hold  -- the client's hold becomes one Erie on the host and a mirror here (erie_rows_off with births_red=guest).
//   plush-birth -- the client's turn of the host's plush is refused; the host's turns (erie_birth_unlisted).
//   leave, alone -- with its guest gone, or none ever, the host's Erie eats the host's cheese.
//   measure     -- two MEASURE lines: a hand copy from class and name alone, and a press on a mirrored drag.
//   walk        -- the host's Erie walks by its own graph, and the client's copy covers the way with its animation walking.
// A guest's acts on its mirror (coop/props/prop_act_erie): feed, hit, cut run on the host's Erie (noask); feed-again,
// feed-wrong-hash, cut-bare are refused (nospend, nohash, notool); feed-full spends nothing while it eats, then the
// cheese is taken; pickup, collect are refused (collect). The word in brackets there is the erie_red value.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::erie_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: a walk in flight is cancelled. The arm itself is one life.
void OnDisconnect();

}  // namespace coop::dev::erie_drill

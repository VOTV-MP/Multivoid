// coop/dev/erie_drill.h -- [dev] the living Erie is the host's (`[dev] erie_drill=<arm>`; VOTVCOOP_ERIE_DRILL, on both
// peers). Each arm says `rig: VERDICT erie ...` where it is judged; a bound only says INVALID. Arms and (reds):
//   mirror      -- the client's one Erie is a mirror, and stands through its own fireDamage (mirror_brain_red on its class).
//   join, join-drag -- a joiner holds the host's Erie or drag, and none of its own save load's (births_red=brings).
//   saved       -- the join's walk names an Erie the birth catch left out (erie_birth_unlisted); the joiner holds it
//                  (erie_walk_off).
//   guest-hold  -- the client's hold becomes one Erie on the host and a mirror here (erie_rows_off with births_red=guest).
//   plush-birth -- the client's turn of the host's plush is refused; the host's turns (erie_birth_unlisted).
//   leave, alone -- with its guest gone, or none ever, the host's Erie eats the host's cheese.
//   measure     -- two MEASURE lines: a hand copy from class and name alone, and a press on a mirrored drag.
//   walk        -- the host's Erie walks by its own graph; the copy covers the way with its animation walking, no montage
//                  and no controller, its mesh facing as the host's (mirror_brain_red; nomeshturn).
// The arms of a guest's acts, and of what a guest sees, stand above the namespace below.

#pragma once

namespace coop::net { class Session; }

// A guest's acts on its mirror: feed and cut run on the host's Erie (noask); hit is one hit intent (noclaim); cut's press is
// one cut and no intent (swingboth); feed-again, feed-wrong-hash, cut-bare are refused (nospend, nohash, notool); feed-full
// asks nothing while the copy eats, then the cheese is taken; collect is refused (collect); feed-kept and feed-kept-full: the
// food leaves the hand at the press and is back, or lies at the feet, when not eaten (letgo). pickup, pickup-throw,
// pickup-fall, pickup-leave: the guest carries the host's Erie, and lets it go, throws it, falls, or leaves (collect, nohold;
// nothrow; noletgo; noleave).
// What a guest sees: born-parked, five mirrors born parked (latemark); eat-seen, the host's meal with the food in its hand
// and the happy effect (nopropmesh, noattached); feed-turn, the Erie facing the guest who fed it, on both (noserve); carry,
// the arms up while the host's carries and down after its throw (nocarry); evil, the laugh once as the evil one stands (noflat);
// join-eating, a joiner sees a meal from its middle (show_drill_red=states); join-own-save, a joiner's own save bears none
// of its two Eries (births_red=brings); many, fifty Eries with MEASURE lines of frame time, pose bytes and copies bound.
// A word in brackets with no row of its own is the erie_red value.
namespace coop::dev::erie_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// The host cut the save it sends to the joiner of `peerSlot`. A latched read when the drill is off. Game thread.
void NoteCaptured(int peerSlot);

// A session's end: a walk in flight is cancelled. The arm itself is one life.
void OnDisconnect();

}  // namespace coop::dev::erie_drill

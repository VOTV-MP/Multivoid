// coop/dev/kerfur_colour_drill.h -- [dev] checks that a guest sees the host's kerfur: its brain off, its colour, its
// looks and its end (ini kerfur_colour_drill=on / env VOTVCOOP_KERFUR_COLOUR_DRILL; BOTH peers, the same value).
// The legs, in order: the guest's copy of an Omega is refused its BeginPlay; a box's and its creature's colour are the
// same after the host's pick and the guest's, a gamer's paint moves, refused picks change nothing; the looks of a
// sentient, spooky, murdering Omega; all of it again after a rejoin; a copy's end takes its face.
// The rig's rejoin marker is `[KCOL] guest: life 1 is over`; the second life runs with
// VOTVCOOP_KERFUR_COLOUR_REJOIN=1. The end line is `rig: VERDICT kerfur-colour PASS`, FAIL with the leg and both
// values, or INVALID naming what did not come; nothing runs after it. Red arms: omega_red.
// =show ends at the live looks instead, with both players looking at the coloured kerfur, for a picture.
// =held judges what a kerfur holds on both peers (kerfur_colour_drill_held_*), with the same rejoin: the host takes,
// moves and takes back a disc; the guest gives its marked disc and takes it back; the host's own press takes; the
// kerfur's end leaves one disc; a box with a disc in it and a cheese go through a second kerfur into the guest's
// inventory. Reds omega_red=held and give; order is a green with the prop's bind held back.
// =strike judges a guest's blow (kerfur_colour_drill_strike): the guest strikes its copy of an Omega once with an
// axe, the call its own swing makes; the host's kerfur ends and every piece it drops stands on both peers.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::kerfur_colour_drill {

// Cache the session, watch the achievement a kerfur box progresses, and listen to the looks the host sends.
// Called from the subsystems Install fanout every pump tick; idempotent. No-op when off.
void Install(coop::net::Session* session);

// Advance this peer's step. Every pump tick in a world. Game thread.
void Tick();

// The session ended: back to the first step. The host's session lives on when its guest leaves, and so do its steps.
void OnDisconnect();

}  // namespace coop::dev::kerfur_colour_drill

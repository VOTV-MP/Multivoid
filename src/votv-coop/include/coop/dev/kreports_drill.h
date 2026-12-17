// coop/dev/kreports_drill.h -- [dev] an Omega's get-reports walks the dishes once, on the host alone (`[dev] kreports_drill`
// on every peer; VOTVCOOP_KREPORTS_DRILL). Once slot 1's join is over the host spawns an Omega in front of itself, takes a red
// disc and runs get_reports on it as its radial press does; the client stays put. The host says `rig: VERDICT kreports ...`:
//   PASS -- the host's Omega began its chain, and slot 1's copy then made a get-reports call of its own that was refused
//           (coop/creatures/kerfur_reports_guard), none of them run;
//   FAIL -- slot 1's copy ran a get-reports task of its own (red kerfur_reports_guard_off, on the client), said at that call.
// A bound only says INVALID, as does a copy that made no call to judge. The dishes themselves are not walked here.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::kreports_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: the drill starts afresh in the next life.
void OnDisconnect();

}  // namespace coop::dev::kreports_drill

// coop/dev/grid_drill.h -- [dev] the power grid across both peers: the panel's presses, the generators' rows and
// their puzzles. Each client press waits for the host's answer to leave the lever flipped.
//   run  -- the client presses the panel's light lever; the host breaks the generator nearest the panel. The client's
//           Activate press from where it stands (generators are 470-620 m out) is rolled back; the host repairs it.
//   puzzle -- as run up to the break; the client's panel must hold the host's puzzle and its later inputs, and the
//           client's own input from out of reach must roll back.
//   puzzlesolve, puzzleflood -- beside the drill's broken generator the client solves its panel and presses
//           Activate, or sends a burst of inputs that the host takes at its rate.
//   upgrade[red], upgraderepair[red|lossred] -- installs the host hands the client, a repair after one (grid_drill_upgrade.h).
//   page -- the client clicks a breaker on the computer's page and walks away: the host takes that press and
//           refuses one clicked from out of reach (grid_drill_page.h).
//   join -- the host breaks the drill's generator as it hosts; the joiner must find the blackout and its puzzle.
//   lockout, lockjoin, red, puzzlered -- the desk virus's 60 s lockout, at world-ready or during the join; the controls.
// Each peer says its grid on "[GRID-DRILL]" lines; the client's DONE line, its copy equal to the host's, ends it.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::grid_drill {

// Game thread, once per pump tick; a latched read when off.
void Tick(coop::net::Session* session);

// The per-session half: a rejoin's peers run their legs again.
void OnDisconnect();

}  // namespace coop::dev::grid_drill

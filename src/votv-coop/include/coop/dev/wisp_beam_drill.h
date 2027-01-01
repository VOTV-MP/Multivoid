// coop/dev/wisp_beam_drill.h -- [dev] where a killer wisp's three beams end (the wisp_beam_drill row, on every peer). The
// HOST, once slot 1's world is ready, makes one harmless killer wisp near itself and leaves it. Each peer asks the wisp's
// beam effects for the ends they were given, and measures each from the limb it belongs to, over 300 frames.
//   A client says `rig: VERDICT wisp-beams PASS` when the ends were at their limbs, FAIL when they were elsewhere or never
//   set, INVALID when they did not read or no wisp came in 180 s. The host logs its own count, the game's own, and says
//   INVALID only. A client that joins later measures the same wisp. Red: wisp_red=no_beams on the client.
// Lines tagged [WISP-BEAMS].

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::wisp_beam_drill {

// Game thread, once per pump tick; a latched read when off.
void Tick(coop::net::Session* session);

// Back to the first step.
void OnDisconnect();

}  // namespace coop::dev::wisp_beam_drill

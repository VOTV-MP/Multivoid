// coop/dev/building_laid_drill.h -- [dev] the laid pieces are the building family's (`[dev] building_laid_drill=rug|sticker|
// candle|faucet|lights|gone|join` on both peers; VOTVCOOP_BUILDING_LAID_DRILL). Each arm says `rig: VERDICT building-laid ...`
// where the answer is judged, never on a clock:
//   rug, sticker, candle, faucet, lights -- the host makes the piece in front of its player (a string of lights laid from a
//              record of three points and finished by its own load) and names it by its element id; the client's copy is bound
//              to that id, of the host's class (a string of lights with the host's point count).
//   gone    -- the host makes a rug, the client says it holds its copy, the host destroys it; the copy is gone.
//   join    -- the host makes a rug, a sticker, a candle and a faucet before the client joins; each is bound on the joiner.
//   put, put_candle, take, take_candle, refused, forged, put_lights -- a client's own act, asked of the host
//              (building_laid_ask); reds building_laid_ask_off, building_laid_commit_off, building_laid_reach_off and
//              building_laid_grant_off.
// Red: building_laid_family_off on the host (a laid piece's birth and join op are not sent): no copy, FAIL. A bound only
// says INVALID.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::building_laid_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// True while the red building_laid_family_off is set: a laid piece's birth and join op are not sent. A latched read.
bool FamilyOff();

}  // namespace coop::dev::building_laid_drill

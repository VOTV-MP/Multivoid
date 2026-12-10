// coop/dev/picture_drill.h -- [dev] a custom picture is the host's, by its file name and by its bytes (`[dev] picture_drill=frame|
// poster|rug|flag|ownpick|join|forged|record` on both peers; VOTVCOOP_PICTURE_DRILL). Each arm says `rig: VERDICT picture-<arm> ...`
// where the answer is applied or judged, never on a clock:
//   frame, poster, rug, flag -- the host writes three pictures into its own Assets folder (mvdrill_<pid>_<n>.png), has the game
//              import them and paints two pieces of the kind, one with picture 0 and one with picture 1; the files are removed
//              at its end, on every verdict. The client (content.custom=all) walks to its copy of the first, and once both
//              pictures are held it picks picture 1's `mv_` entry as the picker does: cancelled on the copy, translated to the
//              host's name, asked of the host, written there and shown on the copy (reds picture_ask_off, picture_publish_off).
//   ownpick -- the client picks a picture of its own folder: refused here, the hint said, nothing asked.
//   join    -- the host names a frame, a held poster, a held rug and a flag before the client joins; the joiner's bound copies
//              show the host's names, which ride the props' records (the prop lane's; this lane has no join step of its own).
//   forged  -- a client's PictureAsk, sent by hand past its gate, for a frame 25 m away is refused and answered with the host's
//              name (red picture_reach_off).
//   record  -- a client's record of a frame with another name, sent as its own, leaves the host's name (red picture_claim_off).
// A bound only says INVALID.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::picture_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: the client's walk is cancelled, the host's picture files are removed.
void OnDisconnect();

}  // namespace coop::dev::picture_drill

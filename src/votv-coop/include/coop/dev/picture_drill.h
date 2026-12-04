// coop/dev/picture_drill.h -- [dev] a custom picture's file name is the host's (`[dev] picture_drill=frame|poster|rug|flag|join|
// forged|record` on both peers; VOTVCOOP_PICTURE_DRILL). Each arm says `rig: VERDICT picture ...` where the answer is applied or
// judged, never on a clock:
//   frame, poster, rug, flag -- the host spawns the piece in front of its player and names it by its element id; the
//              client's director walks it to its copy and it picks a name as the picker does. The pick must be cancelled on
//              the copy, asked of the host, written there and shown on the copy (reds picture_ask_off, picture_publish_off).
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

// A session's end: the client's walk is cancelled.
void OnDisconnect();

}  // namespace coop::dev::picture_drill

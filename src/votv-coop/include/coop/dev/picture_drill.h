// coop/dev/picture_drill.h -- [dev] a custom picture is the host's, by its file name and by its bytes (`[dev] picture_drill=<arm>` on
// both peers; VOTVCOOP_PICTURE_DRILL; the arms and their reds are the row's text). Each arm says `rig: VERDICT picture-<arm> ...`
// where the answer is applied or judged, never on a clock, and a bound only says INVALID. The host writes three pictures per list
// the arm needs into the rig's asset folder (rig_asset_folder; INVALID where it is not set; mvdrill_<pid>_<n>.png), has the game import
// them and paints its pieces with them; the files and the folders it made are removed at its end, on every verdict.
//   frame, poster, rug, flag -- the client walks to its copy, and once two pictures are held picks the second's `mv_` entry.
//   ownpick -- the client picks a picture of its own folder: refused here, nothing asked.
//   cross, join -- every copy of the host's pieces shows the texture the store holds for its row, judged at the POST of its paint.
//   deny, policyoff -- an unanswered prompt ends every ask; content.custom off sends no Want and shows the class default.
//   hostrefresh -- the host writes picture 0's file again and imports: the copy shows the texture of the new id.
//   clientrefresh -- the host repaints the piece with picture 1; the client's own importAssets lists the picture no piece shows again.
//   forged, record -- a client's forged ask and its own forged record change nothing on the host.
//   rejoin, cached, damaged -- the client is killed once its store keeps the pictures and comes back: nothing is asked for (cached
//     shows them with downloads off and no other, then presses Clear), and a damaged kept file is asked for once. Lives: picture_drill_life.
//   hostile -- the host forges one thing (the picture_forge knob); the client says PASS at the refusal it meets, FAIL where it applies.
//   several, later, click, remember, nothing, kept, no (content.custom ask) -- what a yes to the offer window lets be downloaded:
//     the files it listed, later ones only with Remember, none after Not now (picture_drill_consent.cpp).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::picture_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: the client's walk is cancelled. The host's drill end (its pieces, its picture files) runs when its client left
// after its kReady (the arm says INVALID); a client that left before it is a boot relaunch and the host waits for the next, as a
// two-life arm (and kept) does after its first life.
void OnDisconnect();

}  // namespace coop::dev::picture_drill

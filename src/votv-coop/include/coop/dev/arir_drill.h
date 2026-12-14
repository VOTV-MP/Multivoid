// coop/dev/arir_drill.h -- [dev] the hunting Ariral's grab at a client's food is the host's (`[dev] arir_drill=take` on every
// peer; VOTVCOOP_ARIR_DRILL). The director walks slot 1 to the act drill's pad, 29 m from the host, where it takes a shrimp pack
// into its hand. The host runs the arirFollower event, sets its follower down 4 m past slot 1's puppet and has it follow that puppet
// (`specificTarget`, the field the game's own getTarget reads first). The host says `rig: VERDICT arir ...`:
//   PASS -- the follower took the food by its take branch (forceDrop, then pickup), the client's hand was emptied by the host's
//           word, the montage the follower started after it played on slot 1's copy, and the slap of the emptied hand that
//           follows, as in single player, landed from the host while the copy's own hit was refused.
//   FAIL -- the follower punched the puppet instead (red arir_take_off, on the host), the copy took the client's food or hit
//           it on its own (red arir_copy_off, on the client), or the host's montage did not play on the copy (red
//           npc_montage_off, on the host). Each is said where its event lands.
// A bound only says INVALID.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::arir_drill {

// Per frame. A latched read when the drill is off. Game thread.
void Tick(coop::net::Session* session);

// A session's end: the client's walk is cancelled and the drill starts afresh in the next life.
void OnDisconnect();

}  // namespace coop::dev::arir_drill

// coop/dev/photo_tape_drill.h -- drill: a printed photo's picture and a tape's repair are the host's (ini photo_tape_drill=
// off|tape|tape-forged|photo|photo-forged|photo-join / env VOTVCOOP_PHOTO_TAPE_DRILL; the host, slot 1 and slot 2, a fresh
// host). Each arm ends on one `rig: VERDICT photo-tape PASS|FAIL|INVALID` line (coop/session/rig_verdict.h): the host says
// PASS, a peer says FAIL where it decides, a bound or an unreadable world says INVALID. The peers pace each other with
// drill_chat lines; slot 1 is walked by the director. Slot 2 is the rig's second client, joining after slot 1.

#pragma once

//   tape          slot 1, an office tape in its hand, clicks an empty bottle the host dropped at half its health: its
//                 click is cancelled and asked, the host mends its bottle, and slot 1's and slot 2's copies (each set to
//                 half first) read the host's full; then the host's own taped repair reaches both copies the same way.
//                 Reds tape_ask_off (slot 1), tape_broadcast_off (host).
//   tape-forged   slot 1, a tape in its hand, sends a TapeAsk for a bottle frozen 20 m up, its copy set full: the host
//                 refuses it out of reach, its bottle stays at half, and the answer puts slot 1's copy back to half.
//                 Red tape_reach_off (host).
//   photo         slot 1 pockets a paper and clicks a printer camera in the world with an empty hand: asked, refused.
//                 With a printer camera in its hand, its click is granted, the paper taken, the capture filed for slot
//                 1, pocketed as that photo, and slot 2 holds the same picture. Reds photo_ask_off (slot 1),
//                 photo_grant_off (all).
//   photo-forged  slot 1 sends a capture the host never granted: the host drops it. Red photo_grant_off (host).
//   photo-join    slot 1 prints inside slot 2's join, after the world the host streams was taken; slot 2's
//                 picture there is the host's. Red photo_join_off (host).

namespace coop::net { class Session; }

namespace coop::dev::photo_tape_drill {

// Advance this peer's steps. Every pump tick in a world. Game thread. A latched enum read when off.
void Tick(coop::net::Session* session);

// The session ended: back to the first step.
void OnDisconnect();

}  // namespace coop::dev::photo_tape_drill

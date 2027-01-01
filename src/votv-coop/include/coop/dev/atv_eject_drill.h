// coop/dev/atv_eject_drill.h -- [dev] the ATV wheel's presence rule, judged on the world's own ATV
// (atv_eject_drill=host|client on BOTH peers, on a fresh host world; only the client in slot 1 acts, another slot idles).
//   host   -- HOST knocks a rear wheel off its own idle ATV through the game's damageWheel; CLIENT's live copy must lose
//             that wheel with exactly one updTires call (the wheel's bit clear) and no presence skipped.
//   client -- CLIENT walks to the ATV with the director, sits and, syncing it, knocks the wheel off its copy, takes the
//             spare out and fits a wheel into the bare socket. Each is the host's to run (atv_part_intent): after each step
//             both peers hold the same wheels on the ATV and in the world. Then HOST puts a spare into its own ATV's box,
//             which the driver's copy must show. Then CLIENT gets out: a wheel its copy alone loses comes back with the
//             host's next block, and, set 8 cm off, the copy is re-placed three times and left.
// The peers sequence on lobby-chat lines. Arm host ends on the client's "DONE PASS" line. Arm client ends on the client's
// "rig: VERDICT atv-eject-drill"; a failed step also prints "STEP FAIL <step>". Reds: arm host, atv_eject_red (the
// receiving copy's presence rule inverted); arm client, atv_part_red=cancel_off on the client (its bodies run on its own
// copy alone), atv_part_red=tell_off on the host (the driver is not told of the host's spare) and atv_eject_after_red (the two
// steps after the get-out). Each must FAIL.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::atv_eject_drill {

// Advances this peer's phases; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::atv_eject_drill

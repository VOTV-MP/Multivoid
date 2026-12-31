// coop/dev/atv_eject_drill.h -- [dev] the ATV wheel's presence rule, judged on the world's own ATV
// (atv_eject_drill=host|client on BOTH peers, on a fresh host world; only the client in slot 1 acts, another slot idles).
//   host   -- HOST knocks a rear wheel off its own idle ATV through the game's damageWheel; CLIENT's live copy must lose
//             that wheel with exactly one updTires call (the wheel's bit clear) and no presence skipped.
//   client -- CLIENT walks to the ATV with the director, sits and knocks the wheel off its copy; HOST must keep its wheel,
//             count the client's presence as skipped and call no updTires. Then CLIENT gets out: its copy takes the wheel
//             back from the host's next block, and, set 6 cm off the parked author, is re-placed three times and left.
// The peers sequence on lobby-chat lines. Arm host ends on the client's "DONE PASS" line. Arm client ends on the client's
// "rig: VERDICT atv-eject-drill", said after both steps; a failed step also prints "STEP FAIL <step>". Reds:
// atv_eject_red inverts the receiving copy's presence rule (both arms FAIL); atv_eject_after_red fails the two steps.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::atv_eject_drill {

// Advances this peer's phases; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::atv_eject_drill

// coop/dev/hand_copy_drill.h -- [dev] the copies of an item in another player's hand (coop/player/hand_item), with the
// held Erie, whose class asks for its attach parent after its begin play and spawns a live Erie without one.
//
// hand_copy_drill=1 on BOTH peers. A leg passes when one copy stands, attached to the holder's body, for 180 frames with
// the hand's record in it and no live Erie above its base. Leg 1: the client holds, the host judges. Leg 2: the host's
// world gather (memory only) then lists no held Erie and no live Erie more than before, and lists the copy while its
// ignoreSave is off (the control). Leg 3: the host holds, the
// client judges. Leg 5: the host holds, the client rejoins (--rejoin on `handcopy: REJOIN`, --rejoin-env
// VOTVCOOP_HAND_COPY_REJOIN=1) and judges. No leg 4: an item that destroys itself whatever holds it (a grenade) does so
// in its holder's hand too, and the copy goes with the hand; the end to building again is judged by hand_copy_loose.
// Reds (BOTH peers): hand_copy_as_before fails leg 1 with a crowd (to 10 live Eries, leg 2 read too);
// hand_copy_loose fails leg 1 with one live Erie and one copy built. The host says `rig: VERDICT handcopy ...` (the
// client only INVALID, when it cannot take the Erie). No game save; the rig puts its save slot back after a run.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::hand_copy_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

}  // namespace coop::dev::hand_copy_drill

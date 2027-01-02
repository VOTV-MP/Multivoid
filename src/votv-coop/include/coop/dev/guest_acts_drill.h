// coop/dev/guest_acts_drill.h -- [dev] the guest's acts drill (issue 579): what a guest takes, breaks, plants and unhooks is done
// by the host. Host and slot 1; the host sequences, slot 1 acts and answers on the ordered marker stream (drill_marker), so an
// absence is judged only behind a marker sent after the act. Steps of the arm `ways`, FAIL at the first wrong one:
//   sack_off  the guest takes the sack off the drone by the drone's own menu: one sack in both worlds, hasSack 0 on both.
//   sack_on   the guest carries it back under the drone: hasSack 1 on both, no sack left on either.
//   break     a radiation barrel the guest breaks: the shards are the host's, the same count on both. Then a container written
//             unbreakable on both peers: the guest's lethal hit is judged and asks nothing.
//   hole      the guest uses a mushroom seed on a hole the host dug: one plant on both, the seed gone from the hand; then the
//             host plants one in a second hole: one plant more on both.
//   drive     a drive the guest lets fall on an open drive box: one drive in the box on both, none loose; then one the host
//             lets fall.
//   box       the guest holds the box, a drive falls on it and the box is let go: taken once.
// The reds are guest_acts_red's (coop/dev/guest_acts_red.h). A verdict is "guest-acts"; a bound only says INVALID.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::guest_acts_drill {

// Every pump tick, game thread. A latched read when off.
void Tick(coop::net::Session* session);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::guest_acts_drill

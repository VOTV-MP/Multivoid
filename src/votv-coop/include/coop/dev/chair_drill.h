// coop/dev/chair_drill.h -- [dev] players on one sofa of three cushions (`[dev] chair_drill=sit|join`, on the host and slot 1;
// coop/player/chair_seat). The host lays the sofa.
//   sit   slot 1 sits on the first cushion and the host sees its body there; the host's own press on that cushion does nothing,
//         and on the second slot 1 sees the host there; slot 1 stands, and its body is let go; an ask from 30 m away files
//         nothing; slot 1 sits on the third, the host takes the sofa in hand, and slot 1 is stood up.
//   join  the host sits before slot 1 is in: slot 1 sees it there.
// The host says `rig: VERDICT chair PASS|FAIL|INVALID`. Reds: chair_red. MUTATES the world. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::chair_drill {

void Tick(coop::net::Session* session);

}  // namespace coop::dev::chair_drill

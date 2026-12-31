// coop/dev/chair_drill.h -- [dev] players on a sofa of three cushions (`[dev] chair_drill=on`, on the host and slot 1;
// coop/player/chair_seat). The host lays it and sits before slot 1 is in; slot 1 joins and sees it there. Slot 1 sits on the
// first cushion and the host sees its body; the host's press on that cushion does nothing, and on the second slot 1 sees the
// host there. Slot 1 stands and is let go; an ask for a second sofa 30 m off files nothing; ten asks in one tick end on the
// newest; slot 1 sits on the third cushion, the host takes the sofa in hand, and slot 1 is stood up.
// The host says `rig: VERDICT chair PASS|FAIL|INVALID`. Reds: chair_red. MUTATES the world. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::chair_drill {

void Tick(coop::net::Session* session);

}  // namespace coop::dev::chair_drill

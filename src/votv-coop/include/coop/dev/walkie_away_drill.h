// coop/dev/walkie_away_drill.h -- [dev] walkie-talkies of a player who is not in the world (ini walkie_away_drill / env
// VOTVCOOP_WALKIE_AWAY_DRILL). `on`, a host alone: one in the inventory and one in the hand as the game's own nightmare begins;
// neither is in the dream, and after it the first is back in its place with its charge and switch, once, also when the session's
// end came in the middle. `pair`, two peers with the voice's test tone: the client goes to another map and back by a death, then
// into a nightmare and out; each end judges how it hears the other, and the host what the client's profile says during the dream.
// `rig: VERDICT walkie-away` is the host's in `on` and the client's in `pair`, where the host's own is `walkie-away-host`. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::walkie_away_drill {

// Once per frame tail; one latched read when off.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::walkie_away_drill

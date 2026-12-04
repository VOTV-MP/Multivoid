// coop/props/verb_birth.h -- what a client's own verb on a shared prop makes is the host's.
//
// A prop's Blueprint verbs spawn what they make where they run: a log chopped or a gift broken leaves its pieces, a vein
// mined its ore, a bait box opened its bait, a mushroom cut its slices, an empty bottle filled from a gas can its gas
// bottle. Run on a client, the prop's end crossed (the destroy seam) but what it made stood on that client alone. While a
// client's own call of one of those verbs on a shared prop runs (broken, damageByPlayer, actionOptionIndex, playerUsedOn,
// slice, gascanFuel, playerGrabbed; a scope mark on the body, so it ends however the body does), a prop born in it is
// admitted by the drop intent (coop/props/prop_drop_intent) and made by the host with its record, as a torn sheet is. A
// granted act's replay is not one: its result is the act lane's. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::verb_birth {

void Install(coop::net::Session* session);

// Whether a client's own verb on a shared prop is running on this thread now (read at a birth's finish spawn).
bool InVerb();

}  // namespace coop::verb_birth

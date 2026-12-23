// coop/dev/carried_drill.h -- [dev] a guest wears a filled backpack, carries a filled gem box in the inventory, leaves and comes
// back: what is in each record afterwards, and whose slot it names (carried_drill=run, drift, display, hand or old on both
// peers).
//
// The host stands both containers before the client's puppet, filled with different classes and counts, so the client needs
// nothing kept across its lives, and logs every container it has, with its GObjStack index. The client wears the pack by
// its own `equip`, pockets the box, checks that both records hold their fill, sends its profile, waits for the host to
// acknowledge it and leaves; the rig restarts it with carried_drill_life=2, where each record is read again. drift first
// has the host hold a gem box: with hand_skip_init_off the client's display of it takes a GObjStack slot that the host's array
// does not get. display is that step alone, without the red flag: the client's array must be as long after it as before.
// `rig: VERDICT carried PASS` when both records name a slot holding their own fill and no standing container shares it;
// FAIL when either does not (or already before the leave); INVALID when a fixture did not stand, a step passed its
// bound or a record is gone. The client says it; the host says INVALID for its own fixture.
// Run: mp.py smoke --host-fresh --config carried_drill=run --rejoin --rejoin-marker "[CARRIED-DRILL] CLIENT LIFE DONE"
// --rejoin-env VOTVCOOP_CARRIED_DRILL_LIFE=2.

#pragma once

// hand (no rejoin): the client takes the filled gem box into its hand and takes one record out of it by the box's own
// takeObj, as with full pockets; PASS when the first profile poll after it sends and the host's stored profile then holds
// one less, FAIL when it sends nothing. old (rejoin, as run): once the client has left, the host seeds its store with
// a profile of the old form whose two bags name a slot nobody claims and a standing chest's; PASS when the rejoined
// client's first bag holds its records, the second none and the chest still holds its own. Red arms:
// carried_contents_off (the client) with drift, carried_hand_off (the client) with hand, carried_claim_off (the host)
// with old.

namespace coop::net { class Session; }

namespace coop::dev::carried_drill {

// Advances this peer's steps; a latched read when off. Game thread.
void Tick(coop::net::Session* s);

// The session ended: the client's steps start over. The host keeps its fixture, so the client's rejoin meets it and
// spawns no second one.
void OnDisconnect();

}  // namespace coop::dev::carried_drill

// coop/dev/sleep_events_drill.h -- [dev] the eventer's sleep events (`[dev] sleep_events_drill=wake|dream|two|alone`,
// every peer; coop/world/sleep_events). The host judges and says `rig: VERDICT sleepev PASS|FAIL|INVALID`; a guest may
// say FAIL or INVALID of its own steps. The legs, each ending on its own event, and the red arm that fails at it:
//   wake (host and one guest, a bed event stands before the join): w1 the guest's copy is refused (copy_on), w2 a death
//     asleep owes no wake (life_off), w3 a wake runs the event and the body lands (off), w4 the slept-in bed follows on
//     both screens (publish_off), w5 a rest in no bed moves no bed (near_off), w6 the host's own wake moves its bed on
//     both (woken_off).
//   dream (host and one guest, a dreamer stands before the join): d1 the join tells it (join_off), d2 the host dreams it
//     and it is told gone (gone_off), d3 a claim sent awake is refused (judge_off), d4 the guest dreams it.
//   two (host and two guests, a treehouse sleep stands before they join): t1 both copies refused, t2 a leave asleep owes
//     no wake (leave_off), t3 a wake uses it once.
//   alone (a host with no guest, mp.py menudrill --host-world): the host lives a bed event and the lane counts nothing.
// Each arm MUTATES the world (spawned events and dreamers, needs, beds, a death, a kick). Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::sleep_events_drill {

void Tick(coop::net::Session* session);
void OnDisconnect();

}  // namespace coop::dev::sleep_events_drill

// coop/dev/sleep_events_drill.h -- [dev] the eventer's sleep events reach a client (`[dev] sleep_events_drill=bed|treehouse|
// dream|join|forged`, every peer; coop/world/sleep_events). Slot 1 is the client under test; the host judges and says
// `rig: VERDICT sleepev PASS|FAIL|INVALID`, and slot 1 may say FAIL or INVALID of its own steps.
//   bed, treehouse: the host stands the wake event (a bedEvent_C 10 m from slot 1, or an event_arirTreehouseSleep_C);
//     slot 1 sleeps in its nearest bed and wakes once the host holds it resting. PASS: the lane ran the event for that
//     wake and slot 1's body stands at the event's place. Red: sleep_events_off (the wake runs no event: FAIL).
//   dream: the host stands a dreamer_dreambase_C; slot 1 sleeps in a bed of certain nightmare. PASS: its nightmare
//     (nightmare_roll's own roll) is dream_dreambase_C and the host took its claim and ended the dreamer. Red:
//     sleep_events_off on every peer (another dream: FAIL at the client).
//   join: as dream, with the dreamer standing before slot 1 is in the world, so only the join cut tells it. Red:
//     sleep_events_join_off on the host (another dream: FAIL).
//   forged: slot 1 claims the dream while awake. PASS: the host refuses it and its dreamer still waits. Red:
//     sleep_events_judge_off on the host (the dreamer ends: FAIL).
// Each arm MUTATES the world (a spawned event or dreamer, slot 1's need, its bed's dream chance). Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::sleep_events_drill {

void Tick(coop::net::Session* session);
void OnDisconnect();

}  // namespace coop::dev::sleep_events_drill

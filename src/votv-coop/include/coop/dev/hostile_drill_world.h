// coop/dev/hostile_drill_world.h -- the world_latest drill arm, proving a client's alarm, bed and computer press cost
// the host at most their budgets however fast the client sends them, and that the newest value of the two levels still
// lands. A joined client walks to the computer, then sends, in one tick, 121 AlarmState, SleepState and
// LaptopPowerIntent messages each alternating its own value and the other, then the other; the HOST judges by its own
// counts (a run in which no request reached the computer, or in which the sender says it cannot send its flood, is
// INCONCLUSIVE): once it has drained all of them, how many of each level it applied, and that the computer's queue
// kept its cap, refused and counted the rest and pressed at most once; then whether each last level still owed was
// applied by a later payment (a kind the burst already left holding it owes nothing and is not judged), then, once
// the queue is empty and the computer settled, that it still pressed at most once. The bed flood also carries forged ClientRest beds in rotation (a character outside an
// identifier, a nonzero byte past the length, an Awake report with a bed), each of which the host must refuse and
// count. Defensive testing of OUR OWN mod, per coop/dev/hostile_drill.h; nothing here ships enabled.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::hostile_drill::world {

// The sub-arm; None when the active drill arm is not ours.
enum class Arm { None, WorldLatest };

// The arm's name, for the verdict markers.
const char* ArmName(Arm a);

// Client (sender), game thread: once this peer's own join is over, send the flood once.
void TickClient(coop::net::Session* s, Arm a);

// Host (judge), game thread: arm on the first world-ready slot, then judge and print the PASS / FAIL /
// INCONCLUSIVE marker.
void TickHostJudge(coop::net::Session* s, Arm a);

// Back to the un-armed state (disconnect / re-arm).
void OnDisconnect();

}  // namespace coop::dev::hostile_drill::world

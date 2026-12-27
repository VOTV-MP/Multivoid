// coop/creatures/npc_mirror_omega.h -- what a client's copy of a kerfur Omega needs past the entries its rows of
// npc_mirror_families let run: its set-up and its end. Src-local, for the creature lanes. Game thread.

#pragma once

#include <cstdint>

namespace coop::npc_mirror_omega {

// The Omega rows' setUp: the steps of the BeginPlay the copy is refused. An `adopted` twin, the kerfur the client's own
// save loaded, ran its own, so only the timers that one armed are cleared, and a sentient one glows again. False when a
// step did not run.
bool SetUp(void* actor, bool adopted);

// The Omega rows' onEnd, before the copy is destroyed: what it holds let go (coop/creatures/kerfur_held), and the face
// actor destroyed, as its refused ReceiveDestroyed did for the copy's own.
void OnEnd(void* actor);

// The `shown` steps of the Omega's looks, each after a write that changed the copy. The glow only ever comes on, for
// nothing on the host takes `sentient` back, and the murder mode's likewise.
void ShownSentient(void* actor, int32_t value);
void ShownFaceType(void* actor, int32_t value);
void ShownKill(void* actor, int32_t value);

}  // namespace coop::npc_mirror_omega

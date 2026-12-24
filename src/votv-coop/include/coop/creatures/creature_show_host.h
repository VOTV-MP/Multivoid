// coop/creatures/creature_show_host.h -- the host's half of the creature shows: what a host creature shows from inside
// a run its copy does not play is sent as CreatureShow. An act is sent at its call, an audio component's verbs are
// read at the run's end, and a state (a montage, a looping sound, a look) is read from the creature again for a joiner
// and after a send that did not go. Hooks and marks are on only while a guest's world has been ready and a guest is
// here; nothing on the host is cancelled or changed. Coop layer; game thread.

#pragma once

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::creature_show_host {

// Take the session and subscribe to the creatures' spawn sends, to the brain's marked runs and to world changes. Safe
// every tick.
void Install(coop::net::Session* session);

// A guest's world is ready: the hooks and the marks go on. Before the join's creatures are sent. Idempotent.
void Arm();

// Each tick: the states that did not go are read and sent, the shows of births the drain did not enrol are dropped, and
// unlisted assets are named.
void Tick();

// The last guest left, or the session ended: the hooks and the marks go off, and everything kept goes.
void OnDisconnect();

}  // namespace coop::creature_show_host

// coop/props/clump_birth.h -- HOST: a garbage clump the game births of no pile has its element id, and its PropSpawn has
// gone out, within one session tick of its birth, and it then rolls to the peers on the trash roll lane.
//
// The spawn watcher takes a finished spawn of a garbage clump class here as a family. A clump born of a pile already
// carries its pile's id (trash_collect_sync rebound it at the deferred spawn), and a broom stroke's clump is opened by
// trash_roll itself; this family is the rest: an event's rain, a creature's graph, a tool. Its birth callback only
// queues, since the actor's own body has not finished. Its drain, in the same pump tick, mints the id and expresses the
// spawn together (the watcher's own prop path: MarkPropElement, then ExpressIncrementalSpawn, which also expresses the
// clump's generation) and notes the clump to trash_roll, whose roll carries it until it lands, rests or dies. A spawn
// whose express sent nothing is kept for the next drain, three tries in all, and then said as a divergence.
// A clump the queue refused, or one born before the session, is the census's: it enrols and expresses it at its next
// pass, and its roll opens there too. MTA mints an element's id in its constructor and announces it with the add packet
// (CElement.cpp:39). Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::clump_birth {

// Registers the family with the spawn watcher and listens for the world change. Idempotent; called once when the trash
// lane is installed.
void Install();

// Session end: the queue and the class memo go. A clump that was queued and never minted is unbound, and the census takes
// it. Game thread.
void OnDisconnect();

namespace dev {   // read by the clump birth drill (coop/dev/clump_drill); inert unless set
// Told of each pileless clump at the finish of its spawn, before the family's own gates. Null by default.
using BirthFn = void (*)(void* actor);
void SetBirthObserver(BirthFn fn);
}  // namespace dev

}  // namespace coop::clump_birth

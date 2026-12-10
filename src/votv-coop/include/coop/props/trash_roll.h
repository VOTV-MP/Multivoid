// coop/props/trash_roll.h -- HOST: the clumps a broom stroke sets rolling, a push moves or the game
// births in flight cross to every peer as clumps, under the ids they had, and roll there as here.
// The broom copies the pile's to-clump body into its own graph, so the clump is born of the broom's
// bytecode and no verb of the pile's runs. The deferred-spawn seam reads which pile the stroke was
// on out of the broom's frame, moves that pile's id onto the clump at its birth (the husk then dies
// with no id) and notes the clump here. A tick later the finish has placed it and the stroke's push
// has launched it, and it is opened as a carry nobody holds: one to-clump convert, then its pose on
// the host-originated clump stream until the carry latch closes, which the clump's own re-pile, its
// rest or its death decide in trash_channel. A stroke's push also moves clumps lying at rest whose
// carry had closed; their latch opens again with no convert, since they are clumps everywhere
// already. A clump that enters a hand leaves this stream for the hand's. A clump the game births
// of no pile (a creature's graph, an event) is the third opener: clump_birth gives it its id and
// its PropSpawn in its birth frame and notes it here, and it opens as a pushed carry, since it is
// tracked with a generation. Game thread.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::trash_roll {

// Host, from the deferred-spawn seam: `clump` was born of a broom stroke and already carries the
// swept pile's certificate (trash_channel::NoteClumpBorn has run). Game thread.
void NoteSwept(void* clump);

// Host, from the broom's push: `clump` was pushed by a stroke. Game thread.
void NotePushed(void* clump);

// Host, from clump_birth's drain and the census's express: `clump` was born of no pile and now has its
// element id and its generation. Its roll opens at the next Tick as a pushed carry. At most
// kMaxBirthRows such rolls are live at once: past it the clump keeps its id and its spawn and does not
// roll, said once per burst. A birth row still moving after kBirthRowMaxMs is closed with its carry latch and said.
// `why` is "birth" or "census", the route that noted it, for the carry's open line. Game thread.
void NoteBorn(void* clump, const char* why);

constexpr int kMaxBirthRows  = 128;
constexpr int kBirthRowMaxMs = 30000;

// Host, per gameplay tick after trash_channel::TickCarry: open the carry of each clump swept since
// the last tick and of each resting clump pushed, and publish the pose of every clump still rolling
// whose turn it is. `localPlayer` is the local player, whose hand is read this tick.
// Game thread.
void Tick(coop::net::Session& s, void* localPlayer);

// Session end: forget the pending and rolling clumps and zero the tally. Game thread.
void OnDisconnect();

namespace dev {   // read by the clump birth drill (coop/dev/clump_drill); inert unless set
// Told of each birth row that ended by the rest rule: its eid and the clump's place. Null by default.
using RestCloseFn = void (*)(uint32_t eid, float x, float y, float z);
void SetRestCloseObserver(RestCloseFn fn);
// Birth rows opened this session, and live now.
int BirthRowsOpened();
int BirthRowsLive();
// Told of each NoteBorn: the clump and its route ("birth" or "census"). Null by default.
using BornFn = void (*)(void* clump, const char* why);
void SetBornObserver(BornFn fn);
}  // namespace dev

}  // namespace coop::trash_roll

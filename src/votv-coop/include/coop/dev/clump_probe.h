// coop/dev/clump_probe.h -- [dev] the garbage clump's birth and launch, measured (no behaviour change). Ini
// clump_probe=1; BOTH peers. Game thread; plain statics.
//
// HOST: a post hook on GameplayStatics::FinishSpawningActor reads each prop_garbageClump_C descendant the moment its
// spawn finishes (class, element id, place, the root's linear velocity), and the next tick again (place, linear and
// angular velocity, the root's class, whether it simulates, how far it moved). The probed clumps (at most 512) are
// watched every tick by their root's place; a line each second while any is probed says the births, the count alive,
// the count moving over 5 cm/s, the oldest one in flight and the probe's own cost; a clump's death says its age, its
// flight time and its end: converted when a chip pile was born within 50 cm of its last place in that tick, destroyed
// otherwise.
// CLIENT: each PropSpawn'd clump applied logs the mirror's root class, whether it simulates, whether the load catch
// holds it and its place, and a second later how far it moved.
// Lines: "clump_probe: BORN|NEXT-TICK|CENSUS|END|FULL|MIRROR|MIRROR+1s|TOTAL".

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::clump_probe {

// Install the host's finish hook when the row is on; once it has, a call returns at the latch. Re-entered every pump tick.
void Install(coop::net::Session* session);

// Game thread, once per tick: the probed clumps' places, their ends, the census, the mirrors' second reading. A single
// latched read when off.
void Tick();

// The client's apply site: a PropSpawn'd clump `actor` (a live garbage clump) of wire element `elementId` has been
// finished and stamped. A latched read when off.
void OnMirrorApplied(void* actor, uint32_t elementId);

// Session end: the totals are said and the sets cleared.
void OnDisconnect();

}  // namespace coop::dev::clump_probe

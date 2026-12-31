// coop/dev/class_ready_drill.h -- [dev] "the class is loaded" is announced once, and "the class is gone" once, by the object index
// (the class_ready_drill rows, host only).

// class_ready_drill=load: at its world-ready the host watches, through ue_wrap::class_ready, a Blueprint class of the game's prop
// catalog that it has not loaded, loads that class through the engine (the class resolver, on demand), and reads whether the ready
// call came with the loaded class. `rig: VERDICT classready PASS|FAIL|INVALID`, decided on events. Red arm:
// class_ready_announce_off (the index announces nothing, so the class loads and nobody is told).

// class_ready_drill=unload: the same load, then the engine's own purge (ForceGarbageCollection) is asked for until the index
// unlists the class; PASS when the group's gone ran once for that unlisting, FAIL when it did not. `rig: VERDICT
// classready-unload PASS|FAIL|INVALID`. Red arm: class_ready_gone_off (class_ready calls no gone function).

// class_ready_drill=travel (host only) reads what a trip to the menu and back does to classes: at the host's world-ready it records
// every class_ready group, ends the session, travels through the game mode's own transition and loads the save again as [dev]
// menu_autoload does; at the second world-ready it logs one line per group (unlisted, made ready again, stale) and what became of
// each Blueprint class and of the functions our wrappers keep (class_trip_census). `rig: VERDICT classready-travel PASS|FAIL`:
// FAIL when a group is stale or a kept function is dead (reds: class_trip_red); INVALID when the trip does not complete or no class
// went.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::class_ready_drill {

// Per frame. A latched read when the drill is off.
void Tick(coop::net::Session* session);

// The travel arm's steps after the session has ended, from the frame tail (harness::pump::TickFrameTail), which runs at the
// menu and in a world alike. A latched read when the arm is off. Game thread.
void OnFrameTail();

}  // namespace coop::dev::class_ready_drill

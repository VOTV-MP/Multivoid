// coop/dev/class_ready_drill.h -- [dev] "the class is loaded" is announced once, by the object index (the class_ready_drill=load
// row, host only). At its world-ready the host asks ue_wrap::class_ready for a Blueprint class of the game's prop catalog that
// it has not loaded, loads that class through the engine (the class resolver, on demand), and reads whether the callback came
// with the loaded class. `rig: VERDICT classready PASS|FAIL|INVALID`, decided on events. Red arm: class_ready_announce_off (the
// index announces nothing, so the class loads and nobody is told).
//
// The class_ready_drill=travel arm (host only) measures what an entry holds after the world it was called in is gone: at the
// host's world-ready it records every class_ready entry (the class and listing its function was last called with) and ten
// classes' listings, ends the session and travels to the menu through the game mode's own transition, loads the save again as
// [dev] menu_autoload does, and at the second world-ready logs one line per entry (unlisted, called again, pointer changed,
// stale). A measure: `rig: VERDICT classready-travel DONE stale=<n> unlisted=<n>`, or INVALID when the trip does not complete.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::class_ready_drill {

// Per frame. A latched read when the drill is off.
void Tick(coop::net::Session* session);

// The travel arm's steps after the session has ended, from the frame tail (harness::pump::TickFrameTail), which runs at the
// menu and in a world alike. A latched read when the arm is off. Game thread.
void OnFrameTail();

}  // namespace coop::dev::class_ready_drill

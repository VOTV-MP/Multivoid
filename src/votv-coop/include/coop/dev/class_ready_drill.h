// coop/dev/class_ready_drill.h -- [dev] "the class is loaded" is announced once, by the object index (the class_ready_drill=load
// row, host only). At its world-ready the host asks ue_wrap::class_ready for a Blueprint class of the game's prop catalog that
// it has not loaded, loads that class through the engine (the class resolver, on demand), and reads whether the callback came
// with the loaded class. `rig: VERDICT classready PASS|FAIL|INVALID`, decided on events. Red arm: class_ready_announce_off (the
// index announces nothing, so the class loads and nobody is told).
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::class_ready_drill {

// Per frame. A latched read when the drill is off.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::class_ready_drill

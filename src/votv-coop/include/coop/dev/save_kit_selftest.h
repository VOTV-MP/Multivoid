// coop/dev/save_kit_selftest.h -- [dev] the save kit's pieces, called against a save the game itself just wrote
// (row save_kit_selftest, env VOTVCOOP_SAVE_KIT_SELFTEST). On the host peer, once its world and profile are up, it turns
// the autoscreenshot setting on (when off), calls the game's own save (mainGamemode::save, the autosave timer's call) once
// the game's tests for a save pass (coop::save_notice::RefusalNow; the wait says why it waits), and waits for the engine's
// report of the live save object written to the game's slot (another world save, as a joining client's capture, is
// ignored and counted); the setting is put back inside that report, before the game's profile write. On that slot's file
// it calls every piece the kit lands and checks each (the preview reads, the texture import, its size and its bound, a
// scratch image showing it, the rule and unlock readers), then reads a copy cut short inside the preview and expects it
// refused and counted. It says `rig: VERDICT save-kit PASS|FAIL|INVALID`: INVALID when the game's save wrote no preview
// or a bound ran out, FAIL when a piece under test misbehaves. The save is the host's current slot, as its autosave.
// Red: save_kit_selftest_truncate_off.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::save_kit_selftest {

// The pump tick's entry: one latched flag read when off. Arms once per process, on the first tick on which the host is
// ready, and runs on the tick after the engine's write notice. Game thread.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::save_kit_selftest

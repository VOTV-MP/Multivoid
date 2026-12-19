// coop/dev/hs_probe.h -- [dev] WHAT THE GAME'S OWN PLAY DOES, MEASURED FOR HOSTING FROM ITS OWN START GAME
// (measures M1, M2, M3, M6 and M7 of the arc). A measure: it judges nothing of the product, so it has no red arm.
//
// One peer at the main menu with no session, `hs_probe` on, `hs_probe_slot` naming the slot, and `drill_cursor` on. The probe
// presses Start game by posted mouse messages (coop/dev/posted_click), then Story and the slot's row through their own
// OnClicked stubs (ue_wrap::engine::CallBoundEvent), never past the game's lock on Story (its disabled button, gated by the
// main save's tutorial09). It then logs the slot screen's widgets by their real geometry and how often ui_saveSlots_C::Construct
// fired (M2), takes a script_gate hold and counts the script calls the gate probes from there (M7), calls the Play stub on the
// slot screen (ue_wrap::engine::CallBoundEvent) with the game's own state logged before and after it (M1), logs
// lib_C::loadLevel's POST (its __WorldContext, gi.slotName, gi.save_gameInst; M3), and logs each world change and the first frame at which
// world_identity reads Gameplay after it (M6). It ends on `rig: VERDICT hs-probe DONE -- <reason>` and then says the same end as
// PASS (the world read Gameplay) or INVALID (a precondition or a bound failed) for the rig's menu-drill wait.
// With `hs_probe_host` the walk goes on after the slot row through the product's own controls (a posted click on ui/host_bar, then
// on the session window's Host) in place of the direct Play call, and its verdict is the host intent's end.
// DEV-ONLY: it posts messages into the game window and loads a save.

#pragma once

namespace coop::dev::hs_probe {

// The frame tail's entry (harness::pump::TickFrameTail): one latched read when the row is off. Game thread.
void Tick();

}  // namespace coop::dev::hs_probe

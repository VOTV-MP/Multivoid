// coop/dev/hs_drill.h -- [dev] THE PRODUCT DRILL OF HOSTING FROM THE GAME'S OWN START GAME: it walks the game's own screens, measures
// what the game's Play keeps around lib_C::loadLevel (M1, M2, M3, M6, M7 of the arc) and judges the host intent.
//
// One peer at the main menu, no session, `hs_drill` on, `hs_drill_slot` naming the slot, `drill_cursor` on. Start game is a posted
// click; Story and the slot row go through their own OnClicked stubs, never past the game's lock on Story (tutorial09). Then:
//   plain Play (hs_drill alone)  single player: PASS at `hs: world ready, no intent`; FAIL at the first intent armed, bound,
//                                dropped or consumed since the call (hs_sp_red arms one: FAIL at `intent consumed`).
//   host walk (hs_drill_host)    the save notice, the host bar, the window's Host: PASS at consumed plus `rig: READY hosting`;
//                                FAIL at a drop (hs_bind_red). hs_force_early_return makes the drop at the witness the expected
//                                end, and the plain Play after it must PASS.
// Every verdict is decided at its event and said once as `rig: VERDICT hs-drill DONE -- <reason>`; a bound ends INVALID only.
// DEV-ONLY: it posts messages into the game window and loads a save.

#pragma once

namespace coop::dev::hs_drill {

// The frame tail's entry (harness::pump::TickFrameTail): one latched read when the row is off. Game thread.
void Tick();

}  // namespace coop::dev::hs_drill

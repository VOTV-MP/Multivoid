// coop/dev/spawn_menu_drill.h -- [dev] the spawn menu's switch, strip and guest trim on two peers
// (spawn_menu_drill=story|sandbox, with drill_cursor=1; a no-op unless set). Both peers press the game's own key and
// judge what it opened; the host clicks the strip by posted messages. A first failure ends the run.
// story: the switch off opens nothing; the host's holds the menu up; Count 5 at the guest bears five; an allowed guest's
// menu has no toolgun half and no refused row, his click is the host's to make; the right going and the pause menu close
// it; a click into the search box holds it up; a chosen player whose row is dropped is forgotten by the strip.
// sandbox (new_game_mode=sandbox): no switch; a guest's menu is the game's own; the host's has the strip.
// Red arm: spawn_menu_break=ask leaves a guest's click in his own game, and the story step judging it must FAIL.
// The host says `rig: VERDICT spawn-menu PASS|FAIL|INVALID` at every ending, a client's failure included.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::spawn_menu_drill {

void Tick(coop::net::Session* session);

// The session ended: the drill starts over.
void OnDisconnect();

}  // namespace coop::dev::spawn_menu_drill

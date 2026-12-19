// harness/browser_click_arm.h -- TEST-ONLY: the VOTVCOOP_* variables that do what a player's click in the
// multiplayer menu does, so an autonomous run can open the browser and join without a mouse. They
// fire once from the harness timeline, once what a click finds ready is loaded: the master list, the
// nickname seed and the durable identity (a real click comes later still, once the menu
// is up). Each is inert unless set. Hosting has none: it is the game's own Start game, driven by coop/dev/hs_drill.
//
//   BROWSER_OPEN=1           the Join a game button: the update check and the thanks list go to the
//                            chosen master, as a click's do
//   TEST_CONNECT_DIRECT=h:p  the browser's Join by address
//   TEST_JOIN_LOBBY=<id>     a row's Connect through the chosen master, without the row's version check

#pragma once

namespace harness::browser_click_arm {

// Read the variables once and fire what they name. Called once, from the timeline.
void FireFromEnv();

}  // namespace harness::browser_click_arm

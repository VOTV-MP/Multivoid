// coop/dev/show_red.h -- [dev] the switches of the creature shows' drill as the product code reads them: whether the
// drill runs (the show_drill row) and its red arm (show_drill_red). Each row is read once per process; with both off an
// ask costs one test. A red arm is honoured only in a process the test rig started, which carries the run's epoch, so a
// player's ini line alone breaks nothing. Game thread.

#pragma once

namespace coop::dev::show_red {

bool DrillOn();         // show_drill is not off
bool MarksOwnRuns();    // red mark: an entry the copy runs itself is marked shown, as one it does not run
bool SendsNothing();    // red nosend: a show is not put on the wire
bool DropsStates();     // red states: a joiner is sent none of a creature's states
bool DropsHeld();       // red held, once the drill has said so: no state is kept for a copy not bound
bool DropsBirthActs();  // red birth: an act kept for a birth is not put on the wire
bool RevealsHidden();   // red reveal: the curtain lift shows a copy the host hides
bool PlaysHeldAsSent(); // red aged: a montage held for a copy is played as it was sent
// The reds of the looks, honoured only while the drill runs.
bool LeavesOutSkin();   // red noskin: the host sends no skin look
bool LeavesOutShow();   // red nohound: the host sends no hidden look of a fossilhound
bool BornShown();       // red bornshown: a copy of a hidden creature is not made hidden at its birth
bool ClimbsFromZero();  // red climbzero: a copy's climb starts at its beginning whatever the host says
bool RevealsSolid();    // red keepsolid: the curtain lift gives a copy its collision whatever the host says

// The guest's drill, once its rejoin's join is over: from here the red `held` bites.
void ArmHeld();

}  // namespace coop::dev::show_red

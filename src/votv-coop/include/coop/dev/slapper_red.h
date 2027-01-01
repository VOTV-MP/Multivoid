// coop/dev/slapper_red.h -- [dev] the red arms of the births drill's step thief (the slapper_red row), read by the
// product code they break. Read once, and honoured only in a process the test rig started, which carries the run's
// epoch: a player's ini line alone breaks nothing.
//   gate    the summoner's tick is served no guest's camera.
//   target  a guest's slapper and its sub-pawn are not served that guest.
//   anyone  a slapper that hunts one player runs the follower's own pass.
//   deed    a player's act records nobody.
//   leave   a leaver's slapper is not sent away.
//   back    the thing the game puts back is not streamed.

#pragma once

namespace coop::dev::slapper_red {

bool GateUnserved();    // red `gate`
bool TargetUnserved();  // red `target`
bool AnyoneMet();       // red `anyone`
bool DeedUnnoted();     // red `deed`
bool LeaverStays();     // red `leave`
bool ThingUnstreamed();  // red `back`

}  // namespace coop::dev::slapper_red

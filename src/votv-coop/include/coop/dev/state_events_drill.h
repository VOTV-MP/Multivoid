// coop/dev/state_events_drill.h -- [dev] the balance, the base alarm and the drive slots are told by the game's own
// events (`[dev] state_events_drill=<arm>`; VOTVCOOP_STATE_EVENTS_DRILL, the same value on both peers). One run, two
// players, `rig: VERDICT state-events PASS|FAIL|INVALID`; a bound only says INVALID.
//   green       -- the host adds points, flips the alarm and back, seats a drive it spawns in a free slot and pulls it
//                  out; the client's copy follows each; then the client runs its own alarm off and on, and the host's
//                  trigger follows.
//   balance_red, alarm_red, drive_red -- the named lane keeps no mark of the change, so the run must FAIL at that step.
// The drive's seating is no proof of the lane by itself: the client's copy of the drive lies in its own slot's box and
// the game seats it there, told or not. The pull-out is what judges it, and drive_red fails there.
// The rig's marker for the host's end is "rig: VERDICT state-events".

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::state_events_drill {

enum class Lane { Balance, Alarm, Drive };

// The red arm of that lane is on: the lane's watch keeps no mark of the change. A latched read when the drill is off.
// Game thread.
bool Withholds(Lane lane);

// Per net-pump tick, game thread. A latched read when the drill is off.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::state_events_drill

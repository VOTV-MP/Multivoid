// coop/dev/walkie_battery_drill.h -- [dev] the walkie-talkie's battery on one machine (ini walkie_battery_drill=on / env
// VOTVCOOP_WALKIE_BATTERY_DRILL, a host in a world). The buttons are the hand item's own verbs, called as the player's keys call
// them; what each step left is read back from the hand's record, its shown mesh and the personal store, where every battery is
// counted. The game's clock is moved on in small steps for the spending. One line a step and one verdict; the reds are the row's.
// The
// arm `pair` is two peers': what the host reads of a client's walkie-talkie, in its hand and thrown down. Not covered: the charger,
// the look of the display. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::walkie_battery_drill {

// Once per frame tail; one latched read when off.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::walkie_battery_drill

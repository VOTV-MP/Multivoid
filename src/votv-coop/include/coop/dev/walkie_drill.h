// coop/dev/walkie_drill.h -- [dev] the walkie-talkie end to end on one machine (ini walkie_drill=1 / env
// VOTVCOOP_WALKIE_DRILL, a host in a world): the shop lists it; in the hand it wears its own mesh and the radio works; the
// hand's right button (prop_C::playerHandUse_RMB, called as the player's key calls it) makes it the switched-off item with the
// other mesh and the radio silent, and back; a broken tower silences the radio and a repaired one frees it; an empty hand has
// no radio. The item it takes is one of a save from before the batteries, a plain prop_C. One line a step, `walkie-drill: ok|FAIL <step>`, and a verdict. Not covered: sound, a second peer, the inventory.
// Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::walkie_drill {

// Once per frame tail; one latched bool read when off.
void Tick(coop::net::Session* session);

// The hand's right button, as the player's key calls it: switches a held walkie-talkie. False with nothing in the hand.
bool PressHandRmb();
// The left button: changes a held walkie-talkie's battery.
bool PressHandLmb();

}  // namespace coop::dev::walkie_drill

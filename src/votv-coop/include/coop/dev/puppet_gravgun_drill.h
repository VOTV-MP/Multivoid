// coop/dev/puppet_gravgun_drill.h -- [dev] the puppet gravity gun's drill (row puppet_gravgun_drill, on both peers of a
// session). A peer's own watch on comp_gravitygun_C::ReceiveTick counts the ticks of the components that belong to another
// player's puppet, and the ticks that RAN (the gate runs a body's POST only when the body ran). The first tick that runs
// is the FAIL, since a puppet's component that ticks shoots for this machine's player; the fifth refused is the PASS,
// once this machine's own player's component has ticked as many times (the refusal leaves it alone).
// Each peer says its own `rig: VERDICT puppet-gravgun`. Red puppet_gravgun_off: the lane's refusal is off, so the first
// puppet tick runs. Not driven: a shot itself, which needs the gun in a hand and a grabbed prop.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::puppet_gravgun_drill {

// Per frame. A latched read when the drill is off.
void Tick(coop::net::Session* session);

}  // namespace coop::dev::puppet_gravgun_drill
